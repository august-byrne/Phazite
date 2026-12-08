// SPDX-License-Identifier: AGPL-3.0-or-later
// A song's pieces cut from its state (model/versions/internal/SongPieces.h: splitSong() of a SongState) against a second
// writer's pieces of its tree (ReferenceSplitter.h), joined again, and what the split before kept given again (SplitMemory).
#include "GoldenFiles.h"
#include "PiecesAlike.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "TreeForm.h"
#include "devices/delay/Delay.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/ClipsValue.h"
#include "model/base/internal/WholeState.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/internal/Containers.h"
#include "model/modulation/internal/Modulation.h"
#include "model/notes/NotesModel.h"
#include "model/project/ProjectContents.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/SongPieces.h"
#include "model/versions/internal/VersionHistory.h"

#include <limits>
#include <memory>

using namespace phazite;
using namespace phazite::test;

namespace
{
juce::String keepVersion (ProjectContext& context)
{
    REQUIRE (waitForVersionHistory (context));
    std::optional<juce::Result> result;
    REQUIRE (saveVersion (context, [&result] (juce::Result r) { result = r; }));
    REQUIRE (dispatchMessagesUntil ([&result] { return result.has_value(); }, versionHistoryTimeout));
    REQUIRE (result->wasOk());
    REQUIRE (waitForVersionHistory (context));
    return getLastVersion (context)->id;
}

juce::String findBranch (const ProjectContext& context, const juce::String& name)
{
    for (const auto& branch : getBranches (context))
        if (branch.name == name)
            return branch.id;

    return {};
}

// A text that holds what a writer of XML must escape or drop: the five characters XML names, a tab, a line's end and a
// carriage return (escaped in a property's value), DEL (kept), a control character XML 1.0 forbids (dropped), letters past
// ASCII (two bytes each in UTF-8), CJK (three) and an emoji (four, a surrogate pair in UTF-16).
juce::String makeOddText (const juce::String& start)
{
    return start + " & < > \" ' \t|\n|\r|" + juce::String::charToString ((juce::juce_wchar) 0x7f) + "|"
           + juce::String::charToString ((juce::juce_wchar) 0x01) + "|"
           + juce::String::fromUTF8 ("\xc3\xa9\xc3\xbc\xc3\x9f \xe6\xbc\xa2\xe5\xad\x97 \xf0\x9f\x8e\xb9");
}

juce::PluginDescription describeOddPlugin (const juce::String& name)
{
    juce::PluginDescription description;
    description.name = name;
    description.manufacturerName = makeOddText ("Maker");
    description.pluginFormatName = "VST3";
    description.fileOrIdentifier = "C:/Plugins/" + juce::String (name.hashCode()) + ".vst3";
    description.uniqueId = 1234;
    return description;
}

juce::MemoryBlock makeBytes (size_t size)
{
    juce::MemoryBlock bytes (size);

    for (size_t i = 0; i < size; ++i)
        bytes[i] = (char) ((i * 37 + 11) % 256);

    return bytes;
}
} // namespace

TEST_CASE ("Song pieces: the representative project's song cut from its state is cut as a second writer cuts its tree")
{
    // Every saved name of the song in one project (tests/GoldenProjectTests.cpp), as it opens; cut cold, with values for its
    // devices' parameters, and with what a split of it before kept; joined again.
    TestSong s;
    juce::String error;
    const auto golden = getGoldenFolder().getChildFile ("projects/representative.xml");
    const auto copy = s.getProject().getFolder().getChildFile ("Representative.phazite");
    REQUIRE (golden.copyFileTo (copy));
    const auto representative = Project::open (copy, false, error);
    REQUIRE (representative != nullptr);
    const auto state = getSongState (representative->getSong());

    checkPiecesAlike (state, {}, nullptr, PiecesJoined::too);
    checkPiecesAlike (state, makeParameterValues (state), nullptr, PiecesJoined::too);

    SplitMemory memory;
    splitSong (state, {}, &memory);
    checkPiecesAlike (state, {}, &memory, PiecesJoined::too);
    CHECK (memory.clipsGiven > 0);
}

TEST_CASE ("Song pieces: a song whose texts and sizes stress the writer is cut as a second writer cuts its tree")
{
    // Every kind of name a user types (tracks, clips, sections, containers and chains, macros, the project's notes, a
    // plug-in's name and maker) holding what XML escapes or drops and text past ASCII, and an empty one; plug-ins' states of
    // 1, 2 and 3 bytes (each a different end of base 64), a large one, and none (a song holds a state as bytes, which
    // it writes in base 64 as the writer reads it back, so each is out of line); parameters' values on several devices, with odd names; clips of 127, 128 and 129 notes and
    // curves of as many points (runs from 128 on: Schema.h, goesInRuns()); and empty elements (a track, a container's chain).
    TestSong s;
    auto& song = *findSong (s.context);
    const auto odd = makeOddText ("Name");

    renameTrack (s.context, s.firstTrack, odd);
    const auto empty = s.addTrack ("Empty");
    renameTrack (s.context, empty, {});
    setProjectNotes (s.context, makeOddText ("Notes\nof the song"));

    const auto section = addSectionAt (s.context, at (0.0));
    REQUIRE (section.isValid());
    renameSection (s.context, section, makeOddText ("Section"));

    const auto container = addContainer (s.context, s.firstTrack);
    REQUIRE (container.isValid());
    renameContainer (s.context, container, makeOddText ("Container"));
    renameChain (s.context, getChains (song, container).front(), makeOddText ("Chain"));

    {
        const UndoStep step (song, "Add Macro");
        REQUIRE (addMacro (song, s.firstTrack, makeOddText ("Macro")).isValid());
    }

    // Plug-ins, their states of each size.
    std::vector<DeviceID> plugins;
    {
        const UndoStep step (song, "Add Plug-ins");

        for (const size_t size : { (size_t) 1, (size_t) 2, (size_t) 3, (size_t) 70000 })
            plugins.push_back (addPluginDevice (
                song, s.firstTrack, describeOddPlugin (makeOddText ("Plug-in " + juce::String ((int) size))), makeBytes (size)));

        plugins.push_back (addPluginDevice (song, s.firstTrack, describeOddPlugin ("Without a state")));
    }

    addOwnDevice (song, s.firstTrack, devices::Delay::typeID);

    // Clips of 127, 128 and 129 notes, each named oddly, one unnamed.
    const auto notesTrack = s.addTrack (makeOddText ("Notes"));
    int clipNumber = 0;

    for (const int count : { 127, 128, 129 })
    {
        const auto clip = addMidiClip (song, notesTrack, { at (clipNumber * 64.0), at (clipNumber * 64.0 + 64.0) },
                                       clipNumber == 0 ? juce::String() : makeOddText ("Clip"));

        for (int i = 0; i < count; ++i)
            addMidiNote (song, clip, 36 + i % 60, at (i * 0.25), lasting (0.125), 1 + i % 127);

        ++clipNumber;
    }

    // Curves of 127, 128 and 129 points, on three tracks.
    for (const int count : { 127, 128, 129 })
    {
        const auto track = s.addTrack ("Curve " + juce::String (count));
        const auto parameter = getAutomatableParameters (song, track).front();
        std::vector<AutomationPoint> points;

        for (int i = 0; i < count; ++i)
            points.push_back ({ at (i * 0.5), (float) ((i * 13) % 100) / 100.0f, i % 3 == 0 ? 0.25f : 0.0f });

        const UndoStep step (song, "Add Points");
        replacePoints (song, parameter, { at (0.0), at (count * 0.5 + 1.0) }, points);
    }

    const auto state = getSongState (song);

    // What the song holds reached the writer as typed (what the model keeps of a name is the model's to say).
    const auto text = writeElement (writeSongTree (state)).toString();
    CHECK (text.contains (juce::String::fromUTF8 ("\xf0\x9f\x8e\xb9")));
    CHECK (text.contains ("&amp; &lt; &gt; &quot;"));

    // Values for every device's parameters, odd names among them.
    auto values = makeParameterValues (state);

    for (const auto plugin : plugins)
        values[plugin.getRaw()].push_back ({ odd, makeOddText ("Parameter"), 0.125f });

    checkPiecesAlike (state, {}, nullptr, PiecesJoined::too);
    checkPiecesAlike (state, values, nullptr, PiecesJoined::too);

    SplitMemory memory;
    splitSong (state, values, &memory);
    checkPiecesAlike (state, values, &memory, PiecesJoined::too);
    CHECK (memory.clipsGiven == 3);
}

TEST_CASE ("Song pieces: a split given what the split before kept gives the clips that didn't change, and cuts the one that did")
{
    TestSong s;
    auto& song = *findSong (s.context);
    const auto second = s.addTrack ("Two");
    const auto unchanged = addMidiClip (song, s.firstTrack, { at (0.0), at (16.0) }, "Kept");
    const auto edited = addMidiClip (song, second, { at (0.0), at (64.0) }, "Edited");

    // The edited clip with notes enough for runs (Schema.h: goesInRuns()), so that a note added changes one run of them.
    for (int i = 0; i < 300; ++i)
        addMidiNote (song, edited, 48 + i % 24, at (i * 0.2), lasting (0.1));

    addMidiNote (song, unchanged, 60, at (1.0), lasting (1.0));

    SplitMemory memory;
    const auto before = splitSong (getSongState (song), {}, &memory);
    CHECK (memory.clipsGiven == 0); // nothing kept before the first

    addMidiNote (song, edited, 90, at (30.05), lasting (0.1));
    const auto state = getSongState (song);
    const auto after = splitSong (state, {}, &memory);
    CHECK (memory.clipsGiven == 1); // the clip that didn't change, given; the other cut again

    // The same pieces as the state's cut cold, and as a second writer's of its tree; joined again, its tree.
    const auto cold = splitSong (state);
    CHECK (after.song == cold.song);
    CHECK (after.pieces == cold.pieces);
    checkPiecesAlike (state, {}, nullptr, PiecesJoined::too);

    // One note added changes its own run and what names it (the clip, its track, the song), and the other runs stay.
    auto added = 0;

    for (const auto& [name, bytes] : after.pieces)
        added += before.pieces.count (name) == 0 ? 1 : 0;

    CHECK (added >= 4);
    CHECK (added < 8);

    // Nothing changed: every clip given, the same pieces again.
    const auto again = splitSong (state, {}, &memory);
    CHECK (memory.clipsGiven == 2);
    CHECK (again.pieces == after.pieces);

    // A memory of nothing: cut whole again, the same.
    SplitMemory fresh;
    CHECK (splitSong (state, {}, &fresh).pieces == after.pieces);
    CHECK (fresh.clipsGiven == 0);
}

TEST_CASE ("Song pieces: of two clips on one track, the one that didn't change is given and the edited one cut, as cold")
{
    TestSong s;
    auto& song = *findSong (s.context);
    const auto kept = addMidiClip (song, s.firstTrack, { at (0.0), at (8.0) }, "Kept");
    const auto edited = addMidiClip (song, s.firstTrack, { at (8.0), at (16.0) }, "Edited");
    addMidiNote (song, kept, 60, at (0.0), lasting (1.0));
    addMidiNote (song, edited, 62, at (0.0), lasting (1.0));

    SplitMemory memory;
    splitSong (getSongState (song), {}, &memory);

    // A note added to one, another's renamed: each cut again, the other given.
    addMidiNote (song, edited, 64, at (1.0), lasting (1.0));
    auto state = getSongState (song);
    const auto afterNote = splitSong (state, {}, &memory);
    CHECK (memory.clipsGiven == 1);
    CHECK (afterNote.pieces == splitSong (state).pieces);
    checkPiecesAlike (state, {}, nullptr, PiecesJoined::too);

    renameClips (s.context, { kept }, "Renamed");
    state = getSongState (song);
    const auto afterName = splitSong (state, {}, &memory);
    CHECK (memory.clipsGiven == 1);
    CHECK (afterName.song == splitSong (state).song);
    CHECK (afterName.pieces == splitSong (state).pieces);
}

TEST_CASE ("Song pieces: a clip whose last edit was undone is cut again from the values it had, and comes out the same")
{
    // Undo gives the clip back the notes it had before (values the split before the last kept, not the last): cut again.
    TestSong s;
    auto& song = *findSong (s.context);
    const auto clip = addMidiClip (song, s.firstTrack, { at (0.0), at (8.0) });
    addMidiNote (song, clip, 64, at (0.0), lasting (1.0));

    SplitMemory memory;
    splitSong (getSongState (song), {}, &memory);

    {
        const UndoStep step (song, "Add Note");
        addMidiNote (song, clip, 65, at (1.0), lasting (1.0));
    }

    splitSong (getSongState (song), {}, &memory);
    undo (song);
    checkPiecesAlike (getSongState (song), {}, &memory, PiecesJoined::too);
}

TEST_CASE ("Song pieces: a clip whose start isn't a number is not the clip a split before kept at a number, and is cut again")
{
    // No edit makes one; a value made so here. The beats compare as BeatPosition does, for which a NaN is equal to any number:
    // what the split before kept holds the clip at 2, which writes "2" where this one writes "nan".
    TestSong s;
    auto& song = *findSong (s.context);
    const auto clip = addMidiClip (song, s.firstTrack, { at (2.0), at (6.0) });
    addMidiNote (song, clip, 64, at (0.0), lasting (1.0));
    const auto state = getSongState (song);

    SplitMemory memory;
    splitSong (state, {}, &memory);

    auto notANumber = state;
    auto value = *state.clips.find (clip);
    value.start = BeatPosition::fromBeats (std::numeric_limits<double>::quiet_NaN());
    notANumber.clips = withClip (state.clips, value);

    const ScopedSplitReference comparedBelow (nullptr);
    const auto pieces = splitSong (notANumber, {}, &memory);
    CHECK (memory.clipsGiven == 0);
    CHECK (pieces.pieces == splitSong (notANumber).pieces);
}

TEST_CASE ("Song pieces: after a switch to another branch, the history's next split cuts the song whole")
{
    // The history lets go of what its splits kept as it takes another branch's song: the next version saved gives no clip
    // from a split before it, although a clip is as it was in the version saved before the switch.
    TestSong s;
    auto& song = *findSong (s.context);
    const auto a = addMidiClip (song, s.firstTrack, { at (0.0), at (8.0) }, "A");
    const auto b = addMidiClip (song, s.firstTrack, { at (8.0), at (16.0) }, "B");
    const auto c = addMidiClip (song, s.firstTrack, { at (16.0), at (24.0) }, "C");

    for (const auto clip : { a, b, c })
        addMidiNote (song, clip, 60, at (0.0), lasting (1.0));

    keepVersion (s.context);
    auto* history = getVersionHistory (s.context);
    REQUIRE (history != nullptr);

    // On a branch of its own, one clip changed and saved: the others given.
    REQUIRE (finished (s.context, [&] { return newBranch (s.context, {}, s.save); }));
    addNote (s.context, a, 62, at (1.0), lasting (1.0), 100);
    keepVersion (s.context);
    CHECK (history->countClipsGivenAtLastSplit() == 2);

    // Back on main (A, B and C as they were), another clip changed and saved: cut whole, B given by nothing.
    REQUIRE (finished (s.context, [&] { return switchBranch (s.context, findBranch (s.context, "main"), s.save); }));
    addNote (s.context, c, 62, at (1.0), lasting (1.0), 100);
    keepVersion (s.context);
    CHECK (history->countClipsGivenAtLastSplit() == 0);

    // And the next save after that gives what that one kept.
    addNote (s.context, c, 63, at (2.0), lasting (1.0), 100);
    keepVersion (s.context);
    CHECK (history->countClipsGivenAtLastSplit() == 2);
}
