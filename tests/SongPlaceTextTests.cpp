// SPDX-License-Identifier: AGPL-3.0-or-later
// Places and lengths in the song as Phazite writes them (src/ui/timeline/SongPlaceText.h): places in bars, beats and
// sixteenths, as the transport bar shows the playhead and a drag's readout shows what it moves, and lengths in bars and beats,
// a part of a beat as the grid names it; and each typed as it is written.
#include "TestSong.h"
#include "model/arrangement/GridSettings.h"
#include "ui/timeline/SongPlaceText.h"

namespace
{
phazite::BeatPosition at (double beats)
{
    return phazite::BeatPosition::fromBeats (beats);
}

phazite::BeatDuration lasting (double beats)
{
    return phazite::BeatDuration::fromBeats (beats);
}
} // namespace

TEST_CASE ("Places read as bars, beats and sixteenths, and lengths as bars and beats, by the time signature")
{
    using namespace phazite::ui;
    phazite::test::TestSong song;
    const auto& context = song.context;

    // In 4/4: bar 17 starts at beat 64.
    CHECK (formatBarPosition (context, at (0.0)) == "1.1.1");
    CHECK (formatBarPosition (context, at (65.25)) == "17.2.2");
    CHECK (formatBarPosition (context, at (65.2)) == "17.2.1"); // rounded down, as a clock counts
    CHECK (parseBarPosition (context, "17.2.2") == at (65.25));
    CHECK (parseBarPosition (context, "17") == at (64.0));
    CHECK (parseBarPosition (context, "17 3") == at (66.0));

    // What is no place places nothing, rather than what is left of it once the rest is dropped ("3/4" was bar 34, "-3" bar 3).
    for (const auto* text : { "", "3/4", "-3", "1e5", "bar" })
        CHECK_FALSE (parseBarPosition (context, text).has_value());

    CHECK (formatSongLength (context, at (0.0), lasting (9.5)) == "2 bars 1.5 beats");
    CHECK (formatSongLength (context, at (0.0), lasting (4.0)) == "1 bar");
    CHECK (formatSongLength (context, at (0.0), lasting (1.0)) == "1 beat");
    CHECK (formatSongLength (context, at (0.0), lasting (0.0)) == "0 beats");

    // A part of a beat, alone or after a bar, as the grid names its steps.
    CHECK (formatSongLength (context, at (0.0), lasting (0.25)) == phazite::describeGridStep ({ .level = 7 }));
    CHECK (formatSongLength (context, at (0.0), lasting (0.25)) == "1/4 beat");
    CHECK (formatSongLength (context, at (0.0), lasting (0.75)) == "3/4 beat");
    CHECK (formatSongLength (context, at (0.0), lasting (0.0625)) == "1/16 beat");
    CHECK (formatSongLength (context, at (0.0), lasting (1.0 / 3.0)) == "1/3 beat");
    CHECK (formatSongLength (context, at (0.0), lasting (4.5)) == "1 bar 1/2 beat");

    // In 6/8, a beat is an eighth note and a bar three quarter notes.
    song.setTimeSignature (6, 8);
    CHECK (formatBarPosition (context, at (3.5)) == "2.2.1");
    CHECK (formatSongLength (context, at (0.0), lasting (3.5)) == "1 bar 1 beat");
    CHECK (formatSongLength (context, at (0.0), lasting (0.25)) == "1/2 beat"); // a sixteenth, half of its beat
}

TEST_CASE ("A place off the grid shows how far past its sixteenth it is, and is typed back as it reads")
{
    using namespace phazite::ui;
    phazite::test::TestSong song;
    const auto& context = song.context;

    CHECK (formatExactBarPosition (context, at (65.25)) == "17.2.2"); // on a sixteenth, as everywhere
    CHECK (formatExactBarPosition (context, at (65.3)) == "17.2.2.20");
    CHECK (formatExactBarPosition (context, at (65.2625)) == "17.2.2.05");
    CHECK (formatExactBarPosition (context, at (65.4999)) == "17.2.3"); // as good as on the next one

    for (const auto beats : { 0.0, 65.25, 65.3, 65.2625, 3.9 })
    {
        CAPTURE (beats);
        const auto read = parseBarPosition (context, formatExactBarPosition (context, at (beats)));
        REQUIRE (read.has_value());
        CHECK (read->inBeats() == doctest::Approx (beats));
    }

    // Its last digits are those after a point: half a sixteenth past, as one digit or two.
    CHECK (parseBarPosition (context, "17.2.2.5") == parseBarPosition (context, "17.2.2.50"));
    CHECK (parseBarPosition (context, "17.2.2.5")->inBeats() == doctest::Approx (65.375));

    // A number no song goes as far as places nothing (its digits would run over an integer's).
    CHECK_FALSE (parseBarPosition (context, "1 " + juce::String::repeatedString ("9", 400)).has_value());
}

TEST_CASE ("A length is typed as it reads, in beats alone, or as a note value")
{
    using namespace phazite::ui;
    phazite::test::TestSong song;
    const auto& context = song.context;
    const auto read = [&context] (const juce::String& text)
    {
        const auto length = parseSongLength (context, text, at (0.0));
        return length.has_value() ? length->inBeats() : -1.0;
    };

    for (const auto beats : { 0.0625, 0.25, 1.0 / 3.0, 0.75, 1.0, 2.5, 4.0, 4.25, 9.5, 12.0 })
    {
        CAPTURE (beats);
        CHECK (read (formatSongLength (context, at (0.0), lasting (beats))) == doctest::Approx (beats));
    }

    CHECK (read ("1 bar, 2 beats") == doctest::Approx (6.0));
    CHECK (read ("3") == doctest::Approx (3.0));
    CHECK (read ("1/4") == doctest::Approx (1.0));       // a quarter note
    CHECK (read ("1/4 beat") == doctest::Approx (0.25)); // a quarter of a beat, as the grid means it
    CHECK (read ("1 bar 1/4") == doctest::Approx (4.25));
    CHECK (read ("2 bars") == doctest::Approx (8.0));

    for (const auto* text : { "", "long", "bar", "inf/inf", "1e999/1", "1/0" })
        CHECK (read (text) == doctest::Approx (-1.0));

    // In 6/8 its beats are eighths, and a note value is what it is.
    song.setTimeSignature (6, 8);
    CHECK (read ("1 bar 2 beats") == doctest::Approx (4.0));
    CHECK (read ("1/4") == doctest::Approx (1.0));
    CHECK (read ("1/2 beat") == doctest::Approx (0.25));
    CHECK (read ("3") == doctest::Approx (1.5));
}
