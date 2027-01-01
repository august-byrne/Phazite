// SPDX-License-Identifier: AGPL-3.0-or-later
// Chords as plain values (src/model/chords/ChordValues.h): numerals read and written, what they are in a key, the keys
// progressions play in, and the notes of the parts made from chords; and the progressions that ship with Phazite
// (src/model/chords/Progressions.h).
#include "TestHelpers.h"
#include "model/chords/ChordValues.h"
#include "model/chords/Progressions.h"

#include <algorithm>
#include <set>
#include <utility>

namespace
{
using phazite::ChordType;
using phazite::Key;
using phazite::Numeral;
using phazite::PartStyle;
using phazite::Scale;

const Key cMajor { 0, Scale::major };
const Key aMinor { 9, Scale::minor };

phazite::BeatPosition beat (double beats)
{
    return phazite::BeatPosition::fromBeats (beats);
}

Numeral parse (const char* text)
{
    const auto numeral = phazite::parseNumeral (text);
    INFO (text);
    REQUIRE (numeral.has_value());
    return *numeral;
}

juce::String nameIn (const char* numeral, const Key& key)
{
    return phazite::getChordNameIn (parse (numeral), key);
}

// Chords a bar long each, in a key, from the song's start.
std::vector<phazite::PlacedChord> bars (std::initializer_list<const char*> numerals, const Key& key = cMajor)
{
    std::vector<phazite::PlacedChord> chords;
    auto start = 0.0;

    for (const auto* numeral : numerals)
    {
        chords.push_back ({ { beat (start), beat (start + 4.0) }, parse (numeral), key });
        start += 4.0;
    }

    return chords;
}

std::vector<phazite::NoteData> notesFrom (double from, double to, const std::vector<phazite::NoteData>& notes)
{
    std::vector<phazite::NoteData> found;

    for (const auto& note : notes)
        if (note.start >= beat (from) && note.start < beat (to))
            found.push_back (note);

    return found;
}

std::set<int> getPitchClasses (const std::vector<phazite::NoteData>& notes)
{
    std::set<int> classes;

    for (const auto& note : notes)
        classes.insert (note.pitch % 12);

    return classes;
}

std::vector<int> getPitches (const std::vector<phazite::NoteData>& notes)
{
    std::vector<int> pitches;

    for (const auto& note : notes)
        pitches.push_back (note.pitch);

    return pitches;
}
} // namespace

TEST_CASE ("Numerals: read as progressions write them, and written back")
{
    CHECK (parse ("I") == Numeral { 1, 0, ChordType::major, 0 });
    CHECK (parse ("vi") == Numeral { 6, 0, ChordType::minor, 0 });
    CHECK (parse ("bVII") == Numeral { 7, -1, ChordType::major, 0 });
    CHECK (parse ("#iv") == Numeral { 4, 1, ChordType::minor, 0 });
    CHECK (parse ("ii7") == Numeral { 2, 0, ChordType::minorSeventh, 0 });
    CHECK (parse ("V7") == Numeral { 5, 0, ChordType::dominantSeventh, 0 });
    CHECK (parse ("IVmaj7") == Numeral { 4, 0, ChordType::majorSeventh, 0 });
    CHECK (parse ("viio") == Numeral { 7, 0, ChordType::diminished, 0 });
    CHECK (parse ("iim7b5") == Numeral { 2, 0, ChordType::halfDiminishedSeventh, 0 });
    CHECK (parse ("viio7") == Numeral { 7, 0, ChordType::diminishedSeventh, 0 });
    CHECK (parse ("I+") == Numeral { 1, 0, ChordType::augmented, 0 });
    CHECK (parse ("Vsus4") == Numeral { 5, 0, ChordType::suspendedFourth, 0 });
    CHECK (parse ("I5") == Numeral { 1, 0, ChordType::power, 0 });
    CHECK (parse ("ii9") == Numeral { 2, 0, ChordType::minorNinth, 0 });
    CHECK (parse ("V/1") == Numeral { 5, 0, ChordType::major, 1 });
    CHECK (parse ("V7/3") == Numeral { 5, 0, ChordType::dominantSeventh, 3 });

    // Not numerals: mixed case, a step that isn't one, an unknown kind, a minor chord written as a major one's kind, and
    // an inversion a chord doesn't have.
    for (const auto* text : { "", "Vi", "VIII", "X", "I7b9", "imaj7", "I/3", "I/x", "bb" })
    {
        INFO (text);
        CHECK_FALSE (phazite::parseNumeral (text).has_value());
    }

    // Written back with the signs for diminished and half-diminished chords, which read again as the same chords.
    const auto degree = juce::String (juce::CharPointer_UTF8 ("\xc2\xb0"));
    const auto slashedO = juce::String (juce::CharPointer_UTF8 ("\xc3\xb8"));
    CHECK (phazite::describeNumeral (parse ("bVII")) == juce::String ("bVII"));
    CHECK (phazite::describeNumeral (parse ("ii7")) == juce::String ("ii7"));
    CHECK (phazite::describeNumeral (parse ("V/1")) == juce::String ("V/1"));
    CHECK (phazite::describeNumeral (parse ("viio")) == "vii" + degree);
    CHECK (phazite::describeNumeral (parse ("iim7b5")) == "ii" + slashedO + "7");

    for (const auto* text : { "I", "vi", "bVII", "ii7", "V7", "IVmaj7", "viio", "iim7b5", "viio7", "I+", "Vsus2", "I6", "vi6", "V9",
                              "Imaj9", "ii9", "IV/2", "I5" })
    {
        INFO (text);
        CHECK (phazite::parseNumeral (phazite::describeNumeral (parse (text))) == parse (text));
    }
}

TEST_CASE ("Numerals in a key: roots, notes and names, with the key's flats or sharps")
{
    CHECK (nameIn ("I", cMajor) == juce::String ("C"));
    CHECK (nameIn ("vi", cMajor) == juce::String ("Am"));
    CHECK (nameIn ("bVII", cMajor) == juce::String ("Bb"));
    CHECK (nameIn ("#iv", cMajor) == juce::String ("F#m"));
    CHECK (nameIn ("ii7", cMajor) == juce::String ("Dm7"));
    CHECK (nameIn ("viio", cMajor) == juce::String ("Bdim"));
    CHECK (nameIn ("V/1", cMajor) == juce::String ("G/B"));
    CHECK (nameIn ("IVmaj7", cMajor) == juce::String ("Fmaj7"));
    CHECK (nameIn ("iim7b5", aMinor) == juce::String ("Bm7b5"));

    CHECK (nameIn ("IV", { 5, Scale::major }) == juce::String ("Bb"));   // F major has a flat
    CHECK (nameIn ("iii", { 4, Scale::major }) == juce::String ("G#m")); // E major has sharps
    CHECK (nameIn ("VI", { 2, Scale::minor }) == juce::String ("Bb"));   // D minor has a flat
    CHECK (nameIn ("i", aMinor) == juce::String ("Am"));
    CHECK (nameIn ("VII", aMinor) == juce::String ("G"));

    CHECK (phazite::getRootIn (parse ("bVII"), cMajor) == 10);
    CHECK (phazite::getPitchClassesIn (parse ("I"), cMajor) == std::vector<int> { 0, 4, 7 });
    CHECK (phazite::getPitchClassesIn (parse ("V7/1"), cMajor) == std::vector<int> { 11, 2, 5, 7 });

    // Back from a root and a kind: on a step of the scale, or a lowered step.
    CHECK (phazite::toNumeral (10, ChordType::major, 0, cMajor) == parse ("bVII"));
    CHECK (phazite::toNumeral (9, ChordType::minor, 0, cMajor) == parse ("vi"));
    CHECK (phazite::toNumeral (4, ChordType::major, 0, aMinor) == parse ("V"));
    CHECK (phazite::toNumeral (10, ChordType::major, 0, aMinor) == parse ("bII"));
}

TEST_CASE ("A key is named with its root spelled as its chords are, with the flats or sharps of its signature")
{
    // Keys were named with JUCE's sharps: "A# major" beside its chords spelled "Eb" (known bug 50).
    CHECK (phazite::describeKey ({ 10, Scale::major }) == juce::String ("Bb major"));
    CHECK (nameIn ("I", { 10, Scale::major }) == juce::String ("Bb"));
    CHECK (nameIn ("IV", { 10, Scale::major }) == juce::String ("Eb"));
    CHECK (phazite::describeKey ({ 3, Scale::major }) == juce::String ("Eb major"));
    CHECK (phazite::describeKey ({ 8, Scale::major }) == juce::String ("Ab major"));
    CHECK (phazite::describeKey ({ 1, Scale::major }) == juce::String ("Db major"));
    CHECK (phazite::describeKey ({ 6, Scale::major }) == juce::String ("F# major"));
    CHECK (phazite::describeKey ({ 5, Scale::minor }) == juce::String ("F minor"));    // A flat major's
    CHECK (phazite::describeKey ({ 10, Scale::minor }) == juce::String ("Bb minor"));  // D flat major's
    CHECK (phazite::describeKey ({ 1, Scale::minor }) == juce::String ("C# minor"));   // E major's
    CHECK (phazite::describeKey ({ 3, Scale::dorian }) == juce::String ("Eb dorian")); // D flat major's
    CHECK (phazite::describeKey (cMajor) == juce::String ("C major"));
    CHECK (phazite::describeKey (aMinor) == juce::String ("A minor"));

    // Every key's name begins with its I chord's root, as the chord lane spells it.
    for (const auto scale : { Scale::major, Scale::minor })
        for (int root = 0; root < 12; ++root)
            CHECK (phazite::describeKey ({ root, scale })
                       .startsWith (nameIn (scale == Scale::major ? "I" : "i", { root, scale }).trimCharactersAtEnd ("m") + " "));
}

TEST_CASE ("The chords of a key's scale, and the key a progression plays in")
{
    const auto describeAll = [] (const Key& key)
    {
        juce::StringArray names;

        for (const auto& numeral : phazite::getDiatonicChords (key))
            names.add (phazite::getChordNameIn (numeral, key));

        return names.joinIntoString (" ");
    };

    CHECK (describeAll (cMajor) == juce::String ("C Dm Em F G Am Bdim"));
    CHECK (describeAll (aMinor) == juce::String ("Am Bdim C Dm Em F G"));
    CHECK (describeAll ({ 9, Scale::harmonicMinor }) == juce::String ("Am Bdim Caug Dm E F G#dim"));
    CHECK (describeAll ({ 2, Scale::dorian }) == juce::String ("Dm Em F G Am Bdim C"));

    CHECK (phazite::hasMajorThird (cMajor));
    CHECK (phazite::hasMajorThird ({ 7, Scale::mixolydian }));
    CHECK_FALSE (phazite::hasMajorThird (aMinor));

    // The same third: the song's key's root. Another: the key with the song's key's notes.
    CHECK (phazite::getKeyForProgression (cMajor, Scale::major) == cMajor);
    CHECK (phazite::getKeyForProgression (aMinor, Scale::minor) == aMinor);
    CHECK (phazite::getKeyForProgression (cMajor, Scale::minor) == aMinor);
    CHECK (phazite::getKeyForProgression (aMinor, Scale::major) == cMajor);
    CHECK (phazite::getKeyForProgression ({ 2, Scale::dorian }, Scale::major) == cMajor);
    CHECK (phazite::getKeyForProgression ({ 7, Scale::mixolydian }, Scale::minor) == aMinor);
}

TEST_CASE ("Chord kinds keep the names projects save them by")
{
    for (const auto& shape : phazite::getChordShapes())
    {
        const auto saved = phazite::getSavedChordTypeName (shape.type);
        INFO (shape.name);
        CHECK (saved.isNotEmpty());
        CHECK (phazite::findChordType (saved) == shape.type);
    }

    CHECK (phazite::getSavedChordTypeName (ChordType::dominantSeventh) == juce::String ("dominantSeventh"));
    CHECK (phazite::getSavedChordTypeName (ChordType::halfDiminishedSeventh) == juce::String ("halfDiminishedSeventh"));
    CHECK_FALSE (phazite::findChordType ("seventh").has_value());
}

TEST_CASE ("Chords written as notes: held chords that move little, around middle C")
{
    const phazite::ClipID clip = phazite::ClipID::fromRaw (7);
    const auto chords = bars ({ "I", "vi", "IV", "V" });
    const auto notes = phazite::makePartNotes (chords, PartStyle::sustainedTriads, { beat (0.0), beat (16.0) }, clip);
    REQUIRE (notes.size() == 12);

    const std::set<int> expected[] = { { 0, 4, 7 }, { 9, 0, 4 }, { 5, 9, 0 }, { 7, 11, 2 } };
    std::vector<int> previous;

    for (int bar = 0; bar < 4; ++bar)
    {
        const auto chord = notesFrom (bar * 4.0, bar * 4.0 + 4.0, notes);
        REQUIRE (chord.size() == 3);
        CHECK (getPitchClasses (chord) == expected[bar]);

        for (const auto& note : chord)
        {
            CHECK (note.clip == clip);
            CHECK (note.length.inBeats() == doctest::Approx (4.0));
            CHECK (note.pitch >= 48);
            CHECK (note.pitch <= 76);
        }

        // Each voice moves at most a few semitones to the next chord.
        auto pitches = getPitches (chord);
        std::sort (pitches.begin(), pitches.end());

        if (! previous.empty())
            for (size_t i = 0; i < pitches.size(); ++i)
                CHECK (std::abs (pitches[i] - previous[i]) <= 4);

        previous = pitches;
    }

    // Spread chords: the root low, with its fifth, and the rest an octave above (the fifth again among them).
    const auto spread = getPitches (phazite::makePartNotes (bars ({ "I" }), PartStyle::spreadChords, { beat (0.0), beat (4.0) }, clip));
    CHECK (spread == std::vector<int> { 48, 55, 64, 67 });

    // Every chord with its own notes only: a perfect fifth over the bass whatever the chord gave a diminished or augmented
    // chord a note it doesn't hold, and an inverted one a fifth over its third (known bug 51).
    const auto spreadOf = [clip] (const char* numeral)
    {
        const auto chord = bars ({ numeral });
        const auto part = phazite::makePartNotes (chord, PartStyle::spreadChords, { beat (0.0), beat (4.0) }, clip);
        const auto classes = phazite::getPitchClassesIn (chord.front().numeral, cMajor);
        INFO (numeral);
        REQUIRE (! part.empty());
        CHECK (getPitchClasses (part) == std::set<int> (classes.begin(), classes.end()));
        CHECK (part.front().pitch % 12 == classes.front()); // the bass lowest
        return getPitches (part);
    };

    CHECK (spreadOf ("viio") == std::vector<int> { 59, 65, 74, 77 }); // B dim: B with its flat fifth, F
    CHECK (spreadOf ("III+") == std::vector<int> { 52, 60, 68, 72 }); // E aug: E with its sharp fifth, C
    CHECK (spreadOf ("I/1") == std::vector<int> { 52, 55, 67, 72 });  // C over E: E with the fifth, G
    CHECK (spreadOf ("I/2") == std::vector<int> { 55, 60, 72, 76 });  // C over G: G with the root, C
}

TEST_CASE ("Chords written as notes: offbeat stabs and roots, cut at the range's edges")
{
    const phazite::ClipID clip = phazite::ClipID::fromRaw (7);

    const auto stabs = phazite::makePartNotes (bars ({ "I" }), PartStyle::offbeatStabs, { beat (0.0), beat (4.0) }, clip);
    REQUIRE (stabs.size() == 12);
    CHECK (stabs[0].start.inBeats() == doctest::Approx (0.5));
    CHECK (stabs[0].length.inBeats() == doctest::Approx (0.25));

    // Bass: the root from C2 up, or an inversion's lowest note.
    const auto roots = phazite::makePartNotes (bars ({ "I", "vi", "IV", "V/1" }), PartStyle::bassRoots, { beat (0.0), beat (16.0) }, clip);
    CHECK (getPitches (roots) == std::vector<int> { 36, 45, 41, 47 });

    // A bass that steps past C2, down or up, keeps stepping, as far down as G1, rather than leaping a seventh.
    const auto bassOf = [clip] (std::initializer_list<const char*> numerals)
    {
        const auto end = beat (4.0 * (double) numerals.size());
        return getPitches (phazite::makePartNotes (bars (numerals), PartStyle::bassRoots, { beat (0.0), end }, clip));
    };

    CHECK (bassOf ({ "Imaj7", "V/1", "vi7", "IVmaj7" }) == std::vector<int> { 36, 35, 33, 41 });
    CHECK (bassOf ({ "I", "V/1", "vi", "V", "IV" }) == std::vector<int> { 36, 35, 33, 31, 41 });
    CHECK (bassOf ({ "i", "bVII", "bVI", "bVII", "i" }) == std::vector<int> { 36, 34, 32, 34, 36 });
    CHECK (bassOf ({ "bVI", "bVII", "i", "v" }) == std::vector<int> { 32, 34, 36, 43 });

    // A range that starts and ends inside chords: held notes are cut to it, and steps before it are left out.
    const auto cut = phazite::makePartNotes (bars ({ "I", "vi" }), PartStyle::sustainedTriads, { beat (2.0), beat (6.0) }, clip);
    REQUIRE (cut.size() == 6);

    for (const auto& note : cut)
    {
        CHECK (note.start >= beat (2.0));
        CHECK (note.getEnd() <= beat (6.0));
        CHECK (note.length.inBeats() == doctest::Approx (2.0));
    }

    const auto cutStabs = phazite::makePartNotes (bars ({ "I" }), PartStyle::offbeatStabs, { beat (1.5), beat (4.0) }, clip);
    CHECK (cutStabs.size() == 9); // the three stabs from beat 1.5, of three notes each
}

TEST_CASE ("The progressions that ship with Phazite")
{
    const auto& progressions = phazite::getBuiltInProgressions();
    CHECK (progressions.size() == 118);

    std::set<juce::String> ids, sequences;

    for (const auto& progression : progressions)
    {
        INFO (progression.id);
        CHECK (ids.insert (progression.id).second);
        CHECK (progression.name.isNotEmpty());
        CHECK (progression.feel.isNotEmpty());
        CHECK_FALSE (progression.moods.isEmpty());
        CHECK_FALSE (progression.genres.isEmpty());
        CHECK_FALSE (progression.chords.empty());
        CHECK ((progression.scale == Scale::major || progression.scale == Scale::minor));

        // Whole bars, so that a progression repeats on the bar.
        CHECK (std::fmod (progression.getLengthInBars(), 1.0) == doctest::Approx (0.0));

        // No other is the same chords for as long.
        juce::String sequence (progression.scale == Scale::major ? "major" : "minor");

        for (const auto& chord : progression.chords)
            sequence << " " << phazite::describeNumeral (chord.numeral) << "*" << chord.bars;

        CHECK (sequences.insert (sequence).second);
    }

    // The design's starting set (docs/design.md, section 14) is there.
    for (const auto* id : { "popAnthem", "wistfulPop", "doowop", "jazzTwoFiveOne", "epicMinor", "drivingMinor", "darkMinor",
                            "threeChordRock", "mixolydianRock", "royalRoad", "andalusian", "twelveBarBlues" })
    {
        INFO (id);
        CHECK (phazite::findProgression (id) != nullptr);
    }

    const auto* anthem = phazite::findProgression ("popAnthem");
    REQUIRE (anthem != nullptr);
    CHECK (anthem->describeNumerals() == juce::String ("I - V - vi - IV"));
    CHECK (phazite::getChordNamesIn (*anthem, cMajor).joinIntoString (" ") == juce::String ("C G Am F"));
    CHECK (phazite::getChordNamesIn (*anthem, { 2, Scale::major }).joinIntoString (" ") == juce::String ("D A Bm G"));

    // A minor progression in a major key plays in its relative minor, and the other way round.
    const auto* epic = phazite::findProgression ("epicMinor");
    REQUIRE (epic != nullptr);
    CHECK (phazite::getChordNamesIn (*epic, cMajor).joinIntoString (" ") == juce::String ("Am F C G"));
    CHECK (phazite::getChordNamesIn (*anthem, aMinor).joinIntoString (" ") == juce::String ("C G Am F"));

    const auto* blues = phazite::findProgression ("twelveBarBlues");
    REQUIRE (blues != nullptr);
    CHECK (blues->getLengthInBars() == doctest::Approx (12.0));

    // Chords from outside the key, and a bass that moves under one chord.
    const auto namesOf = [] (const char* id, const Key& key)
    {
        const auto* progression = phazite::findProgression (id);
        return progression != nullptr ? phazite::getChordNamesIn (*progression, key).joinIntoString (" ") : juce::String();
    };

    CHECK (namesOf ("parallelSevenths", aMinor) == juce::String ("Am7 Em7 Gm7 Dm7"));
    CHECK (namesOf ("fallingLine", aMinor) == juce::String ("Am Am7/G F#m7b5 Am/E"));
    CHECK (namesOf ("coldSemitone", { 0, Scale::minor }) == juce::String ("Cm G/B"));
    CHECK (namesOf ("creepingUp", aMinor) == juce::String ("Am F Em/G G#dim"));
    CHECK (namesOf ("smoothLanding", cMajor) == juce::String ("Dm7 Db7 Cmaj7"));
    CHECK (namesOf ("gospelWalkUp", cMajor) == juce::String ("F F#dim7 C/G A7 Dm7 G7 C"));

    // Moods and genres, each once, in alphabetical order, and the progressions with them.
    CHECK (phazite::getProgressionMoods().contains ("dark"));
    CHECK (phazite::getProgressionGenres().contains ("jazz"));

    for (const auto& tags : { phazite::getProgressionMoods(), phazite::getProgressionGenres() })
    {
        auto sorted = tags;
        sorted.removeDuplicates (true);
        sorted.sort (true);
        CHECK (tags == sorted);
    }

    // Each of these has several to choose from.
    for (const auto* genre : { "UK garage", "future bass", "dubstep", "drum and bass", "techno", "synthwave", "house", "trance", "trap",
                               "drill", "hip-hop", "R&B", "latin", "reggaeton", "salsa", "bossa nova", "afrobeats", "reggae" })
    {
        INFO (genre);
        CHECK (phazite::findProgressions ({}, genre).size() >= 7);
    }

    const auto dark = phazite::findProgressions ("dark", {});
    CHECK (std::find (dark.begin(), dark.end(), phazite::findProgression ("darkMinor")) != dark.end());
    CHECK (std::find (dark.begin(), dark.end(), anthem) == dark.end());

    const auto darkTrap = phazite::findProgressions ("dark", "trap");
    CHECK_FALSE (darkTrap.empty());

    for (const auto* progression : darkTrap)
        CHECK ((progression->moods.contains ("dark") && progression->genres.contains ("trap")));

    CHECK (phazite::findProgressions ({}, {}).size() == progressions.size());

    // The ones common in some genres, for the Genre Guide: those that are one of them most of all, by the order of their own
    // genres, first; each once.
    const auto placeIn = [] (const phazite::Progression& progression, const juce::StringArray& genres)
    {
        for (int i = 0; i < progression.genres.size(); ++i)
            if (genres.contains (progression.genres[i]))
                return i;

        return -1;
    };

    for (const auto& genres : { juce::StringArray { "house" }, juce::StringArray { "soul", "gospel" } })
    {
        CAPTURE (genres.joinIntoString (", ").toStdString());
        const auto common = phazite::findCommonProgressions (genres);
        CHECK (std::set<const phazite::Progression*> (common.begin(), common.end()).size() == common.size());
        CHECK ((int) common.size()
               == std::ranges::count_if (progressions, [&] (const auto& progression) { return placeIn (progression, genres) >= 0; }));
        REQUIRE_FALSE (common.empty());
        CHECK (placeIn (*common.front(), genres) == 0);

        for (size_t i = 1; i < common.size(); ++i)
            CHECK (placeIn (*common[i - 1], genres) <= placeIn (*common[i], genres));
    }

    CHECK (phazite::findCommonProgressions ({}).empty());

    // The most typical ones named come first, in their order, and one that isn't of the genres is left out.
    const auto house = phazite::findCommonProgressions ({ "house" });
    const auto typicalFirst = phazite::findCommonProgressions ({ "house" }, { "riseToMinor", "twelveBarBlues", "epicMinor" });
    REQUIRE (typicalFirst.size() == house.size());
    CHECK (typicalFirst[0]->id == juce::String ("riseToMinor"));
    CHECK (typicalFirst[1]->id == juce::String ("epicMinor"));
    CHECK (typicalFirst[2] == house.front());
    CHECK (std::set<const phazite::Progression*> (typicalFirst.begin(), typicalFirst.end())
           == std::set<const phazite::Progression*> (house.begin(), house.end()));

    // Am - F - C - G is one of the library's progressions in major and one in minor: the genre's list has the first of them.
    for (const auto& [first, twin] : { std::pair { "epicMinor", "wistfulPop" }, std::pair { "wistfulPop", "epicMinor" } })
    {
        CAPTURE (first);
        juce::StringArray listed;

        for (const auto* progression : phazite::findCommonProgressions ({ "EDM" }, { first }))
            listed.add (progression->id);

        CHECK (listed[0] == juce::String (first));
        CHECK_FALSE (listed.contains (twin));
        CHECK (phazite::findProgressions ({}, "EDM").size() > (size_t) listed.size()); // the library's window has both
    }

    // A progression's entry: numerals with lengths in bars, and nothing for one with a chord that isn't a numeral.
    const auto entry = juce::JSON::parse (R"({ "id": "test", "name": "Test", "scale": "minor", "chords": "i*2 VII*0.5 v7*1.5" })");
    const auto read = phazite::Progression::fromJSON (entry);
    REQUIRE (read.has_value());
    CHECK (read->scale == Scale::minor);
    REQUIRE (read->chords.size() == 3);
    CHECK (read->chords[1].bars == doctest::Approx (0.5));
    CHECK (read->chords[2].numeral == parse ("v7"));
    CHECK (read->getLengthInBars() == doctest::Approx (4.0));

    CHECK_FALSE (phazite::Progression::fromJSON (juce::JSON::parse (R"({ "id": "x", "name": "X", "chords": "I Q" })")).has_value());
    CHECK_FALSE (phazite::Progression::fromJSON (juce::JSON::parse (R"({ "id": "x", "name": "X", "chords": "" })")).has_value());
    CHECK_FALSE (phazite::Progression::fromJSON (juce::JSON::parse (R"({ "name": "X", "chords": "I" })")).has_value());
}
