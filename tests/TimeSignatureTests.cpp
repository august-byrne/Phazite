// SPDX-License-Identifier: AGPL-3.0-or-later
// The time signature's changes along the song in the model (src/model/transport/internal/Tempo.h; roadmap step S7.8): added,
// changed, moved and deleted, each on a bar's start and one exact undo step; those after one staying with the music, the bar
// before them cut short and completed; sections that take theirs along; and what the metronome, the count-in and the bars
// make of them. The rulers' flags are TimeSignatureFlagTests.cpp's.
#include "EnginePlayback.h"
#include "SongCheck.h"
#include "TestClips.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "TestTracks.h"
#include "UndoCheck.h"
#include "devices/synth/Synth.h"
#include "engine/transport/Click.h"
#include "model/arrangement/TimelineModel.h"
#include "model/arrangement/internal/Arrangement.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/chords/ChordModel.h"
#include "model/chords/Progressions.h"
#include "model/chords/internal/Chords.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/TempoModel.h"
#include "model/transport/internal/Tempo.h"
#include "player/engine/internal/AudioIO.h"
#include "player/engine/internal/LiveInput.h"

#include <cmath>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <tuple>
#include <vector>

namespace phazite::test
{
namespace
{
    // The song's time signatures, by the beat each starts at: "0:4/4 32:3/4".
    juce::String describe (const std::vector<TimeSignatureChange>& changes)
    {
        juce::StringArray all;

        for (const auto& change : changes)
            all.add (juce::String (change.beat.inBeats()) + ":" + juce::String (change.signature.numerator) + "/"
                     + juce::String (change.signature.denominator));

        return all.joinIntoString (" ");
    }

    juce::String describe (const Song& song)
    {
        return describe (getTimeSignatureChanges (song));
    }

    // Where its first bars start: "0 4 8".
    juce::String describeBars (const Bars& bars, int count)
    {
        juce::StringArray all;

        for (int bar = 0; bar < count; ++bar)
            all.add (juce::String (bars.getBarStart (bar).inBeats()));

        return all.joinIntoString (" ");
    }
} // namespace

TEST_CASE ("A time signature change is added from the start of its bar, changed, moved from bar line to bar line and deleted, each one "
           "exact undo step")
{
    const auto songPtr = createSong(); // in 4/4
    auto& song = *songPtr;
    ProjectContext context { getEngineContext() };
    setSong (context, songPtr.get());
    song.getHistory().clear();
    UndoCheck undo (song);
    CHECK_FALSE (hasTimeSignatureChanges (song));

    // In the middle of bar 9: from its start, until the next.
    undo.check ("Add Time Signature Change", [&] { addTimeSignatureChange (context, at (34.5), { 3, 4 }); });
    CHECK (song.getHistory().getUndoName() == juce::String ("Add Time Signature Change"));
    CHECK (describe (song) == juce::String ("0:4/4 32:3/4"));
    CHECK (hasTimeSignatureChanges (context));
    CHECK (getTimeSignatureAt (context, at (31.9)) == TimeSignature { 4, 4 });
    CHECK (getTimeSignatureAt (context, at (32.0)) == TimeSignature { 3, 4 });
    CHECK (getBars (song).getBarAt (at (38.0)) == 10); // bar 9 is three beats long

    // Another in its bars, and one that starts there already made another.
    undo.check ("Add another", [&] { addTimeSignatureChange (context, at (56.0), { 4, 4 }); });
    CHECK (describe (song) == juce::String ("0:4/4 32:3/4 56:4/4"));
    undo.check ("Add one where one is", [&] { addTimeSignatureChange (context, at (57.0), { 5, 4 }); });
    CHECK (describe (song) == juce::String ("0:4/4 32:3/4 56:5/4"));

    // The one where a beat is, changed, up to the next; the song's own from its start.
    undo.check ("Change Time Signature", [&] { setTimeSignatureAt (context, at (50.0), { 6, 8 }); });
    CHECK (song.getHistory().getUndoName() == juce::String ("Change Time Signature"));
    CHECK (describe (song) == juce::String ("0:4/4 32:6/8 56:5/4"));
    undo.check ("Change the first", [&] { setTimeSignature (song, { 2, 4 }); });
    CHECK (describe (song) == juce::String ("0:2/4 32:6/8 56:5/4"));
    CHECK (getTimeSignature (song) == TimeSignature { 2, 4 });

    // Moved to the bar line nearest, of the bars as they are without it; those after it stay where they are.
    CHECK (getTimeSignatureMove (context, at (32.0), at (24.9)) == at (24.0));
    CHECK (getTimeSignatureMove (context, at (32.0), at (25.1)) == at (26.0));
    CHECK (getTimeSignatureMove (context, at (32.0), at (-3.0)) == at (2.0)); // never onto the song's own
    CHECK_FALSE (getTimeSignatureMove (context, at (0.0), at (8.0)).has_value());
    CHECK_FALSE (getTimeSignatureMove (context, at (30.0), at (8.0)).has_value()); // none starts there
    undo.check ("Move Time Signature Change", [&] { moveTimeSignatureChange (context, at (32.0), at (25.1)); });
    CHECK (song.getHistory().getUndoName() == juce::String ("Move Time Signature Change"));
    CHECK (describe (song) == juce::String ("0:2/4 26:6/8 56:5/4"));

    // Onto another's bar: in its place. And past it.
    undo.check ("Move it onto another", [&] { moveTimeSignatureChange (context, at (26.0), at (56.4)); });
    CHECK (describe (song) == juce::String ("0:2/4 56:6/8"));
    undo.check ("Add one before", [&] { addTimeSignatureChange (context, at (16.0), { 3, 4 }); });
    undo.check ("Move it past the other", [&] { moveTimeSignatureChange (context, at (16.0), at (74.0)); });
    CHECK (describe (song) == juce::String ("0:2/4 56:6/8 74:3/4"));

    undo.check ("Delete Time Signature Change", [&] { deleteTimeSignatureChange (context, at (56.0)); });
    CHECK (song.getHistory().getUndoName() == juce::String ("Delete Time Signature Change"));
    CHECK (describe (song) == juce::String ("0:2/4 74:3/4"));
    undo.check ("Delete All Time Signature Changes", [&] { removeTimeSignatureChanges (song); });
    CHECK (song.getHistory().getUndoName() == juce::String ("Delete All Time Signature Changes"));
    CHECK (describe (song) == juce::String ("0:2/4"));

    // Nothing, and no step: one Phazite can't take, one that is there already, one that isn't there, the first deleted.
    const auto steps = song.getHistory().getUndoNames().size();
    addTimeSignatureChange (context, at (8.0), { 4, 3 });
    addTimeSignatureChange (context, at (8.0), { 2, 4 });
    setTimeSignatureAt (context, at (8.0), { 0, 4 });
    setTimeSignatureAt (context, at (8.0), { 2, 4 });
    moveTimeSignatureChange (context, at (0.0), at (8.0));
    moveTimeSignatureChange (context, at (8.0), at (16.0));
    deleteTimeSignatureChange (context, at (0.0));
    deleteTimeSignatureChange (context, at (8.0));
    removeTimeSignatureChanges (song);
    CHECK (describe (song) == juce::String ("0:2/4"));
    CHECK (song.getHistory().getUndoNames().size() == steps);

    undo.walkBackAndForth();
    checkSong (song);
    setSong (context, nullptr);
}

TEST_CASE ("A time signature change that no longer changes anything goes, in the step that left it so")
{
    const auto songPtr = createSong();
    auto& song = *songPtr;
    const auto build = [&song]
    {
        setTimeSignatureChanges (song, { { at (0.0), { 4, 4 } }, { at (32.0), { 3, 4 } }, { at (56.0), { 4, 4 } } });
        song.getHistory().clear();
    };

    // The one between made the others' own, or deleted, where the one after it starts a bar anyway.
    build();
    setTimeSignatureAt (song, at (32.0), { 4, 4 });
    CHECK (describe (song) == juce::String ("0:4/4"));
    phazite::undo (song);
    CHECK (describe (song) == juce::String ("0:4/4 32:3/4 56:4/4"));
    deleteTimeSignatureChange (song, at (32.0));
    CHECK (describe (song) == juce::String ("0:4/4"));

    // Moved past it, too.
    build();
    moveTimeSignatureChange (song, at (32.0), at (64.0));
    CHECK (describe (song) == juce::String ("0:4/4 64:3/4"));

    // Where it starts none, it stays, as the bars after it start there.
    setTimeSignatureChanges (song, { { at (0.0), { 4, 4 } }, { at (32.0), { 3, 4 } }, { at (53.0), { 4, 4 } } });
    deleteTimeSignatureChange (song, at (32.0));
    CHECK (describe (song) == juce::String ("0:4/4 53:4/4"));
    CHECK (getTimeMissingBefore (song, at (53.0)) == lasting (3.0));

    // Until time makes it start one.
    removeTime (song, { at (8.0), at (9.0) });
    CHECK (describe (song) == juce::String ("0:4/4"));

    // A stretch between two of the same taken out leaves one of them.
    build();
    removeTime (song, { at (32.0), at (56.0) });
    CHECK (describe (song) == juce::String ("0:4/4"));
}

TEST_CASE ("Time signature changes stay with the music as what is before them changes, the bar before them cut short, and completed")
{
    const auto songPtr = createSong();
    auto& song = *songPtr;
    ProjectContext context { getEngineContext() };
    setSong (context, songPtr.get());
    const auto tracks = ensureTracks (song, 1);
    const auto chorus = addMidiClip (song, tracks[0], { at (56.0), at (64.0) });
    setTimeSignatureChanges (song, { { at (0.0), { 4, 4 } }, { at (32.0), { 3, 4 } }, { at (56.0), { 4, 4 } } });
    song.getHistory().clear();
    UndoCheck undo (song);

    // Eight bars of 3/4 made 7/8: the seventh ends where the chorus starts, half a beat short.
    CHECK (getTimeMissingBefore (context, at (56.0)) == lasting (0.0));
    undo.check ("Change Time Signature", [&] { setTimeSignatureAt (context, at (32.0), { 7, 8 }); });
    CHECK (describe (song) == juce::String ("0:4/4 32:7/8 56:4/4"));
    CHECK (getTimeMissingBefore (context, at (56.0)).inBeats() == doctest::Approx (0.5));
    const auto bars = getBars (song);
    CHECK (bars.getBarAt (at (55.9)) == 14);
    CHECK (bars.getBarStart (14) == at (53.0));
    CHECK (bars.getBarStart (15) == at (56.0));

    // Completed: the chorus and its time signature half a beat later.
    undo.check ("Complete Bar", [&] { completeBarBefore (context, at (56.0)); });
    CHECK (song.getHistory().getUndoName() == juce::String ("Complete Bar"));
    CHECK (describe (song) == juce::String ("0:4/4 32:7/8 56.5:4/4"));
    CHECK (getClipRange (song, chorus).getStart() == at (56.5));
    CHECK (getTimeMissingBefore (context, at (56.5)) == lasting (0.0));

    // Nothing to complete, and no such change.
    const auto steps = song.getHistory().getUndoNames().size();
    completeBarBefore (context, at (56.5));
    completeBarBefore (context, at (0.0));
    completeBarBefore (context, at (12.0));
    CHECK (song.getHistory().getUndoNames().size() == steps);

    // Time inserted before one moves it with the clips after it.
    undo.check ("Insert Time",
                [&]
                {
                    const UndoStep step (song, "Insert Time");
                    insertTime (song, at (10.0), lasting (2.0));
                });
    CHECK (describe (song) == juce::String ("0:4/4 34:7/8 58.5:4/4"));
    CHECK (getClipRange (song, chorus).getStart() == at (58.5));
    undo.walkBackAndForth();
    setSong (context, nullptr);
}

TEST_CASE ("A section moved or copied takes its time signatures along, and the music around it keeps its bars")
{
    // A verse in 4/4, a bridge in 3/4 and a chorus in 4/4, and an outro in 6/8.
    const auto build = []
    {
        auto song = createSong();
        const auto tracks = ensureTracks (*song, 1);
        setTimeSignatureChanges (*song,
                                 { { at (0.0), { 4, 4 } }, { at (32.0), { 3, 4 } }, { at (56.0), { 4, 4 } }, { at (88.0), { 6, 8 } } });

        for (const auto& [name, start, length] : { std::tuple { "Verse", 0.0, 32.0 }, std::tuple { "Bridge", 32.0, 24.0 },
                                                   std::tuple { "Chorus", 56.0, 32.0 }, std::tuple { "Outro", 88.0, 24.0 } })
        {
            addMidiClip (*song, tracks[0], { at (start), at (start + length) });
            REQUIRE (insertSection (*song, at (start), { .name = name, .length = lasting (length) }).isValid());
        }

        song->getHistory().clear();
        return song;
    };

    const auto sectionCalled = [] (const Song& song, const char* name)
    {
        for (const auto& section : getSections (song))
            if (section.name == name)
                return section.id;

        return SectionID();
    };

    struct Case
    {
        const char* what;
        std::function<void (Song&)> edit;
        const char* after;
    };

    for (const auto& [what, edit, after] :
         { Case { "the bridge after the chorus", [&] (Song& s) { moveSection (s, sectionCalled (s, "Bridge"), at (88.0)); },
                  "0:4/4 64:3/4 88:6/8" },
           Case { "the chorus before the bridge, which is the same",
                  [&] (Song& s) { moveSection (s, sectionCalled (s, "Chorus"), at (32.0)); }, "0:4/4 64:3/4 88:6/8" },
           Case { "the bridge to the song's start", [&] (Song& s) { moveSection (s, sectionCalled (s, "Bridge"), at (0.0)); },
                  "0:3/4 24:4/4 88:6/8" },
           Case { "the outro to the song's start", [&] (Song& s) { moveSection (s, sectionCalled (s, "Outro"), at (0.0)); },
                  "0:6/8 24:4/4 56:3/4 80:4/4" },
           Case { "the verse to the end", [&] (Song& s) { moveSection (s, sectionCalled (s, "Verse"), at (112.0)); },
                  "0:3/4 24:4/4 56:6/8 80:4/4" },
           Case { "the bridge copied at the end", [&] (Song& s) { copySection (s, sectionCalled (s, "Bridge"), at (112.0), false); },
                  "0:4/4 32:3/4 56:4/4 88:6/8 112:3/4" },
           Case { "the bridge duplicated", [&] (Song& s) { duplicateSection (s, sectionCalled (s, "Bridge"), false); },
                  "0:4/4 32:3/4 80:4/4 112:6/8" },
           Case { "the bridge copied before the verse", [&] (Song& s) { copySection (s, sectionCalled (s, "Bridge"), at (0.0), true); },
                  "0:3/4 24:4/4 56:3/4 80:4/4 112:6/8" },
           Case { "the bridge deleted", [&] (Song& s) { deleteSection (s, sectionCalled (s, "Bridge")); }, "0:4/4 64:6/8" } })
    {
        CAPTURE (juce::String (what).toStdString());
        const auto song = build();
        UndoCheck undo (*song);
        undo.checkSeveral (what, [&] { edit (*song); });
        CHECK (describe (*song) == juce::String (after));
        undo.walkBackAndForth();

        // Every section starts a bar still, as its clip does.
        const auto bars = getBars (*song);

        for (const auto& section : getSections (*song))
        {
            CAPTURE (section.name.toStdString());
            CHECK (bars.getBarStart (bars.getBarAt (section.range.getStart())).inBeats()
                   == doctest::Approx (section.range.getStart().inBeats()));
        }
    }

    // One put where the content ends, for the music to come, goes along: 4/4 with 3/4 from beat 32, where the sections end.
    for (const auto& [what, edit, after] : { Case { "the last copied after itself", [&] (Song& s)
                                                    { duplicateSection (s, sectionCalled (s, "Second"), false); }, "0:4/4 48:3/4" },
                                             Case { "the first moved to the end", [&] (Song& s)
                                                    { moveSection (s, sectionCalled (s, "First"), at (32.0)); }, "0:4/4 32:3/4" } })
    {
        CAPTURE (juce::String (what).toStdString());
        const auto song = createSong();
        REQUIRE (insertSection (*song, at (0.0), { .name = "First", .length = lasting (16.0) }).isValid());
        REQUIRE (insertSection (*song, at (16.0), { .name = "Second", .length = lasting (16.0) }).isValid());
        addTimeSignatureChange (*song, at (32.0), { 3, 4 });
        edit (*song);
        CHECK (describe (*song) == juce::String (after));
    }

    // Chords alone after a section that moves keep the bars they were written in: 3/4 from beat 28 on still.
    {
        const auto song = createSong();
        setTimeSignatureChanges (*song, { { at (0.0), { 4, 4 } }, { at (16.0), { 3, 4 } } });
        REQUIRE (insertSection (*song, at (0.0), { .name = "First", .length = lasting (16.0) }).isValid());
        const auto second = insertSection (*song, at (16.0), { .name = "Second", .length = lasting (12.0) });
        putLaneChord (*song, { at (28.0), at (31.0) }, { 1, 0, ChordType::major, 0 });
        moveSection (*song, second, at (0.0));
        CHECK (describe (*song) == juce::String ("0:3/4 12:4/4 28:3/4"));
    }

    // A song of one time signature gets none, wherever a section goes: two beats of it moved leave its bars as they were.
    const auto plain = createSong();
    REQUIRE (insertSection (*plain, at (0.0), { .name = "A", .length = lasting (8.0) }).isValid());
    const auto pickup = insertSection (*plain, at (8.0), { .name = "Pickup", .length = lasting (2.0) });
    moveSection (*plain, pickup, at (0.0));
    CHECK (describe (*plain) == juce::String ("0:4/4"));

    // In one of several, a stretch that starts inside a bar keeps its bars' lines from the first in it on, and what comes
    // after them starts a bar, as it did.
    const auto song = build();
    moveTime (*song, { at (30.0), at (56.0) }, at (0.0));
    CHECK (describe (*song) == juce::String ("0:4/4 2:3/4 26:4/4 56:4/4 88:6/8"));
}

TEST_CASE ("Bars found by halving are the bars found one by one, in a song of a thousand changes, and counted from another beat")
{
    std::vector<TimeSignatureChange> changes;
    juce::Random random (20261223);
    auto beat = 0.0;

    for (int i = 0; i < 1000; ++i)
    {
        const TimeSignature signature { 1 + random.nextInt (12), 2 << random.nextInt (4) };
        changes.push_back ({ at (beat), signature });
        beat += signature.getBarLength().inBeats() * (1 + random.nextInt (4)) + (random.nextInt (5) == 0 ? 0.125 : 0.0);
    }

    const Bars bars (changes);
    CHECK (bars.getTimeSignatures() == changes);

    // Walked bar by bar: each starts where the one before ends, or where a change cuts that short.
    size_t change = 0;
    auto start = 0.0;

    for (int bar = 0; change + 1 < changes.size(); ++bar)
    {
        CAPTURE (bar);
        REQUIRE (bars.getBarStart (bar).inBeats() == doctest::Approx (start));
        REQUIRE (bars.getBarAt (at (start)) == bar);
        const auto length = changes[change].signature.getBarLength().inBeats();
        REQUIRE (bars.getBarAt (at (start + 0.06)) == bar);
        REQUIRE (bars.getBarLength (at (start)).inBeats() == doctest::Approx (length));
        REQUIRE (bars.getTimeSignatureAt (at (start)) == changes[change].signature);
        start += length;

        if (const auto next = changes[change + 1].beat.inBeats(); start > next - 1.0e-9)
        {
            start = next;
            ++change;
        }
    }

    // Counted from a beat inside a bar: the time signature there from it, and the changes after it where they are.
    const Bars plain ({ { at (0.0), { 4, 4 } }, { at (32.0), { 3, 4 } }, { at (56.0), { 4, 4 } } });
    CHECK (describeBars (plain, 12) == juce::String ("0 4 8 12 16 20 24 28 32 35 38 41"));
    CHECK (describe (plain.startingAt (at (30.0)).getTimeSignatures()) == juce::String ("0:4/4 2:3/4 26:4/4"));
    CHECK (describeBars (plain.startingAt (at (30.0)), 5) == juce::String ("0 2 5 8 11"));
    CHECK (describe (plain.startingAt (at (32.0)).getTimeSignatures()) == juce::String ("0:3/4 24:4/4"));
    CHECK (describe (plain.startingAt (at (60.0)).getTimeSignatures()) == juce::String ("0:4/4"));
    CHECK (describe (plain.startingAt (at (0.0)).getTimeSignatures()) == juce::String ("0:4/4 32:3/4 56:4/4"));
}

TEST_CASE ("A length in bars goes along the song's bars, to the same place in its bar, however long each is")
{
    // Eight bars of 4/4, and 3/4 from bar 9; and with its bar 8 cut to two beats, and 6/8 from bar 13.
    const Bars plain ({ { at (0.0), { 4, 4 } }, { at (32.0), { 3, 4 } } });
    CHECK (plain.getPlaceAfter (at (0.0), 2.0) == at (8.0));
    CHECK (plain.getPlaceAfter (at (28.0), 2.0) == at (35.0));  // bars 8 and 9: four beats and three
    CHECK (plain.getPlaceAfter (at (30.0), 1.0) == at (34.0));  // the third beat of bar 8, and of bar 9
    CHECK (plain.getPlaceAfter (at (30.0), 2.0) == at (37.0));  // and of bar 10
    CHECK (plain.getPlaceAfter (at (35.0), -2.0) == at (28.0)); // and back
    CHECK (plain.getPlaceAfter (at (28.0), 1.5) == at (33.5));  // half of one of three beats after it
    CHECK (plain.getPlaceAfter (at (6.0), 0.0) == at (6.0));
    CHECK (plain.countBars (at (28.0), at (35.0)) == 2);
    CHECK (plain.countBars (at (28.0), at (34.9)) == 1);
    CHECK (plain.countBars (at (30.0), at (33.9)) == 0);
    CHECK (plain.countBars (at (30.0), at (34.0)) == 1);
    CHECK (plain.countBars (at (30.0), at (12.0)) == 0);

    const Bars cut ({ { at (0.0), { 4, 4 } }, { at (30.0), { 3, 4 } }, { at (42.0), { 6, 8 } } });
    CHECK (cut.getPlaceAfter (at (28.0), 1.0) == at (30.0));
    CHECK (cut.getPlaceAfter (at (28.0), 0.5) == at (30.0)); // no further than the bar goes
    CHECK (cut.getPlaceAfter (at (29.0), 1.0) == at (31.0));
    CHECK (cut.countBars (at (28.0), at (30.0)) == 1);
    CHECK (cut.countBars (at (24.0), at (45.0)) == 7); // bar 7, bar 8 cut short, four of 3/4 and one of 6/8
    CHECK (cut.getPlaceAfter (at (24.0), 7.0) == at (45.0));

    // Far past any song: where its bars end.
    CHECK (std::isfinite (plain.getPlaceAfter (at (0.0), 1.0e300).inBeats()));
    CHECK (std::isfinite (plain.getPlaceAfter (at (0.0), -1.0e300).inBeats()));
}

TEST_CASE ("Clips and progressions are laid out along the song's bars, a short one too")
{
    const auto songPtr = createSong();
    auto& song = *songPtr;
    const auto track = ensureTracks (song, 1)[0];
    setTimeSignatureChanges (song, { { at (0.0), { 4, 4 } }, { at (14.0), { 3, 4 } }, { at (20.0), { 6, 8 } } }); // bar 4 has two beats

    // A clip a bar long, from a bar's start and from inside one.
    CHECK (getClipRange (song, insertBarLongMidiClip (song, track, at (8.0), nullptr)) == BeatRange (at (8.0), at (12.0)));
    CHECK (getClipRange (song, insertBarLongMidiClip (song, track, at (12.0), nullptr)) == BeatRange (at (12.0), at (14.0)));
    CHECK (getClipRange (song, insertBarLongMidiClip (song, track, at (15.0), nullptr)) == BeatRange (at (15.0), at (18.0)));

    // A progression of a chord a bar, from bar 3: each chord starts its bar.
    Progression progression;
    progression.chords = { { { 1, 0, ChordType::major, 0 }, 1.0 }, { { 5, 0, ChordType::major, 0 }, 1.0 } };
    putProgression (song, progression, { at (8.0), at (26.0) });
    ProjectContext context { getEngineContext() };
    setSong (context, songPtr.get());
    const auto startsOf = [&context]
    {
        juce::StringArray starts;

        for (const auto& chord : getLaneChords (context))
            starts.add (juce::String (chord.range.getStart().inBeats()));

        return starts.joinIntoString (" ");
    };
    CHECK (startsOf() == juce::String ("8 12 14 17 20 23"));

    // Of two chords a bar, bar 4's second has no room, and bar 5's first starts on time.
    progression.chords = { { { 1, 0, ChordType::major, 0 }, 0.5 }, { { 5, 0, ChordType::major, 0 }, 0.5 } };
    putProgression (song, progression, { at (8.0), at (20.0) });
    CHECK (startsOf() == juce::String ("8 10 12 14 15.5 17 18.5 20 23"));
    CHECK (getProgressionLength (context, progression, at (12.0)) == lasting (2.0));
    CHECK (getProgressionLength (context, progression, at (14.0)) == lasting (3.0));
    setSong (context, nullptr);
    checkSong (song);
}

TEST_CASE ("Capture makes a clip of the song's bars where playback starts, however long each is there")
{
    // 4/4 at 120 BPM, bar 4 cut to two beats by 3/4 from bar 5; playback starts in bar 4. So many quarter notes played while
    // stopped, with a clip there or not: where the clip made of them is.
    const auto captureInBar4 = [] (int numNotes, bool clipThere)
    {
        TestSong song;
        song.setTempo (120.0);
        song.setInstrument (song.firstTrack, devices::Synth::typeID);
        song.setSwitch ("transport.countIn", false);
        song.addMidiClip (song.firstTrack, 0.0, 4.0);
        setTimeSignatureChanges (*findSong (song.context), { { at (0.0), { 4, 4 } }, { at (14.0), { 3, 4 } } });

        if (clipThere)
            song.addMidiClip (song.firstTrack, 12.0, 2.0);

        routeLiveMidiInput (*findSong (song.context));
        EnginePlayback playback;
        playback.play (0.01);
        movePlayhead (song.context, at (13.0));

        for (int i = 0; i < numNotes; ++i)
        {
            auto& audio = getAudioIO (getEngineContext());
            audio.playLive (juce::MidiMessage::noteOn (1, 60 + i, 0.8f));
            playback.play (0.4);
            audio.playLive (juce::MidiMessage::noteOff (1, 60 + i));
            playback.play (0.1);
        }

        const auto before = getClips (song.context, song.firstTrack).size();
        song.run ("transport.capture");
        const auto clips = getClips (song.context, song.firstTrack);
        REQUIRE (clips.size() == before + 1);
        return clips.back().range;
    };

    CHECK (captureInBar4 (2, false) == BeatRange (at (12.0), at (14.0))); // the short bar alone
    CHECK (captureInBar4 (3, false) == BeatRange (at (12.0), at (17.0))); // and the next, of three beats
    CHECK (captureInBar4 (3, true) == BeatRange (at (14.0), at (17.0)));  // after the clip there, that one alone
    CHECK (captureInBar4 (4, true) == BeatRange (at (14.0), at (20.0)));
}

TEST_CASE ("A MIDI file's time signature changes come into a song without clips; a song with clips keeps its bars")
{
    // A pickup of one beat, then 4/4, 7/8 from its third bar and one Phazite doesn't take, after two events damaged so that they
    // say none (a note of 1/2 to the power of 200, and an event cut short); a note over all of it. And the same in one time
    // signature throughout.
    TemporaryFolder temp;
    const auto write = [&temp] (const char* name, std::initializer_list<std::tuple<double, int, int>> signatures)
    {
        juce::MidiMessageSequence events;

        for (const auto& [beat, numerator, denominator] : signatures)
            events.addEvent (juce::MidiMessage::timeSignatureMetaEvent (numerator, denominator), beat * 960.0);

        const juce::uint8 tooFine[] = { 0xff, 0x58, 4, 5, 200, 24, 8 }, cutShort[] = { 0xff, 0x58, 1, 3 };
        events.addEvent (juce::MidiMessage (tooFine, (int) std::size (tooFine)), 2.0 * 960.0);
        events.addEvent (juce::MidiMessage (cutShort, (int) std::size (cutShort)), 3.0 * 960.0);
        events.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0.0);
        events.addEvent (juce::MidiMessage::noteOff (1, 60), 13.0 * 960.0);
        events.updateMatchedPairs();
        juce::MidiFile midi;
        midi.setTicksPerQuarterNote (960);
        midi.addTrack (events);
        const auto file = temp.folder.getChildFile (name);
        juce::FileOutputStream out (file);
        REQUIRE (out.openedOk());
        REQUIRE (midi.writeTo (out));
        return file;
    };
    const auto changing = write ("Changing.mid", { { 0.0, 1, 4 }, { 1.0, 4, 4 }, { 9.0, 7, 8 }, { 12.5, 64, 4 } });
    const auto steady = write ("Steady.mid", { { 0.0, 3, 4 } });

    // From where it is dropped, the song's own before it; its clip as long as its bars are, to the end of its last note's.
    const auto droppedPtr = createSong();
    auto& dropped = *droppedPtr;
    UndoCheck undo (dropped);
    ClipID clip;
    undo.check ("Add File",
                [&]
                {
                    const UndoStep step (dropped, "Add File");
                    clip = importFile (dropped, getTrackIDs (dropped)[0], changing, at (8.0));
                });
    REQUIRE (clip.isValid());
    CHECK (describe (dropped) == juce::String ("0:4/4 8:1/4 9:4/4 17:7/8"));
    CHECK (getClipRange (dropped, clip) == BeatRange (at (8.0), at (24.0)));
    undo.walkBackAndForth();
    checkSong (dropped);

    // At the song's start, its first is the song's.
    const auto atStartPtr = createSong();
    REQUIRE (importFile (*atStartPtr, getTrackIDs (*atStartPtr)[0], changing, {}).isValid());
    CHECK (describe (*atStartPtr) == juce::String ("0:1/4 1:4/4 9:7/8"));

    // One that says only what comes later is in 4/4 until then, MIDI's own.
    const auto laterPtr = createSong();
    REQUIRE (importFile (*laterPtr, getTrackIDs (*laterPtr)[0], write ("Later.mid", { { 8.0, 3, 4 } }), {}).isValid());
    CHECK (describe (*laterPtr) == juce::String ("0:4/4 8:3/4"));

    // One that keeps to one time signature leaves the song its own, as its tempo is left; and so does any in a song with clips.
    const auto otherPtr = createSong();
    auto& other = *otherPtr;
    const auto track = getTrackIDs (other)[0];
    REQUIRE (importFile (other, track, steady, {}).isValid());
    CHECK (describe (other) == juce::String ("0:4/4"));
    REQUIRE (importFile (other, track, changing, at (16.0)).isValid());
    CHECK (describe (other) == juce::String ("0:4/4"));
}

TEST_CASE ("A time signature change added at a bar moves the bar lines, the metronome's clicks and the count-in, while the song plays too")
{
    TestSong song;
    auto& state = *findSong (song.context);
    song.setTempo (120.0);
    song.setInstrument (song.firstTrack, devices::Synth::typeID);
    song.addMidiClip (song.firstTrack, 0.0, 32.0);
    song.setSwitch ("transport.metronome", true);
    addTimeSignatureChange (song.context, at (4.0), { 3, 4 });
    addTimeSignatureChange (song.context, at (10.0), { 6, 8 });
    CHECK (describeBars (getBars (state), 6) == juce::String ("0 4 7 10 13 16"));

    // Where clicks start in what was played, by beats from its start, the louder ones, a bar's first, marked: "0! 1 2 3 4!".
    constexpr auto beat = 24000, window = 2000; // samples
    const auto loud = engine::makeClick (EnginePlayback::sampleRate, true).getMagnitude (0, window);
    const auto quiet = engine::makeClick (EnginePlayback::sampleRate, false).getMagnitude (0, window);
    REQUIRE (loud > quiet * 1.1f);
    const auto findClicks = [&] (const juce::AudioBuffer<float>& played)
    {
        juce::StringArray clicks;

        for (int half = 0; half * beat / 2 + window <= played.getNumSamples(); ++half)
            if (const auto level = played.getMagnitude (0, half * beat / 2, window); level > quiet * 0.5f)
                clicks.add (juce::String (half / 2.0) + (level > (loud + quiet) / 2.0f ? "!" : ""));

        return clicks.joinIntoString (" ");
    };

    EnginePlayback playback;
    song.run ("transport.playStop");
    CHECK (findClicks (playback.play (6.75)) == juce::String ("0! 1 2 3 4! 5 6 7! 8 9 10! 10.5 11 11.5 12 12.5 13!"));
    song.run ("transport.playStop");
    playback.play (0.5);

    // A take from bar 2, counted in: a bar as long as that one, on its beats, and then the song.
    song.setSwitch ("transport.countIn", true);
    const juce::ScopeGuard countInOff { [&song] { song.setSwitch ("transport.countIn", false); } }; // the app's setting
    routeLiveMidiInput (state);
    movePlayhead (song.context, at (4.0));
    song.run ("transport.record");
    CHECK (findClicks (playback.play (3.0)) == juce::String ("0! 1 2 3! 4 5"));
    song.run ("transport.record");
    playback.play (0.5);

    // One added while the song plays: the bars from the next beat on.
    movePlayhead (song.context, at (16.0));
    song.run ("transport.playStop");
    CHECK (findClicks (playback.play (0.5)) == juce::String ("0! 0.5"));
    addTimeSignatureChange (song.context, at (16.0), { 2, 4 });
    CHECK (findClicks (playback.play (2.5)) == juce::String ("0 1! 2 3! 4"));
    song.run ("transport.playStop");
}

TEST_CASE ("Delete All Time Signature Changes is a command, while the song has some")
{
    const auto songPtr = createSong();
    auto& song = *songPtr;
    ProjectContext context { getEngineContext() };
    setSong (context, songPtr.get());
    CommandRegistry registry;
    addTempoCommands (registry, getSelection (context));
    const auto* command = registry.find ("transport.removeTimeSignatureChanges");
    REQUIRE (command != nullptr);
    CHECK_FALSE (CommandRegistry::isEnabled (*command));
    addTimeSignatureChange (song, at (16.0), { 3, 4 });
    CHECK (CommandRegistry::isEnabled (*command));
    UndoCheck undo (song);
    undo.command (registry, "transport.removeTimeSignatureChanges");
    CHECK (describe (song) == juce::String ("0:4/4"));
    CHECK_FALSE (CommandRegistry::isEnabled (*command));
    setSong (context, nullptr);
}
} // namespace phazite::test
