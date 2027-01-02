// SPDX-License-Identifier: AGPL-3.0-or-later
// The versions' store (docs/design/versions.md): a song in pieces and back, the packs they go in, and the branches, the current
// one and the audio files' hashes beside them.
#include "ApplyFromTree.h"
#include "ReferenceDiff.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "TestSongOwn.h"
#include "TreeForm.h"
#include "UiTestHelpers.h"
#include "devices/drums/DrumSampler.h"
#include "devices/eq/Equalizer.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "song/arrangement/internal/Clips.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/base/internal/ElementTree.h"
#include "song/base/internal/Schema.h"
#include "song/base/internal/SongState.h"
#include "song/base/internal/SongText.h"
#include "song/commands/internal/Undo.h"
#include "song/devices/internal/DrumKit.h"
#include "song/devices/internal/SamplerSound.h"
#include "song/mixer/internal/Containers.h"
#include "song/mixer/internal/Mixer.h"
#include "song/notes/internal/Notes.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"
#include "song/versions/VersionsModel.h"
#include "song/versions/internal/ApplySong.h"
#include "song/versions/internal/SongDiff.h"
#include "song/versions/internal/SongPieces.h"
#include "song/versions/internal/VersionHistory.h"
#include "song/versions/internal/VersionStore.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>

#include <juce_core/juce_core.h>
#include <juce_cryptography/juce_cryptography.h>
#include <juce_data_structures/juce_data_structures.h>

namespace
{
using namespace phazite::test;
namespace schema = phazite::schema;

// A song with what a piece holds: tracks with clips, one with many notes (in runs), Phazite's own devices, a plug-in's
// element with a state, a curve, a section and a tempo.
struct PiecesSong
{
    phazite::Song::Ptr song = phazite::createSong();
    std::vector<phazite::TrackID> tracks = phazite::ensureTracks (*song, 3);
    phazite::ClipID longClip, shortClip;
    phazite::DeviceID eq, plugin;

    PiecesSong()
    {
        phazite::setTrackName (*song, tracks[0], "Bass");
        phazite::setChannelVolume (*song, tracks[0], -6.0f);
        phazite::test::setOwnInstrument (*song, tracks[0], phazite::devices::Synth::typeID);
        eq = phazite::test::addOwnDevice (*song, tracks[0], phazite::devices::Equalizer::typeID);

        longClip = addMidiClip (*song, tracks[0], { at (0.0), at (64.0) }, "Long");
        shortClip = addMidiClip (*song, tracks[1], { at (0.0), at (4.0) }, "Short");

        for (int i = 0; i < 600; ++i)
            addMidiNote (*song, longClip, 36 + i % 24, at (i * 0.1), lasting (0.1), 90 + i % 30);

        addMidiNote (*song, shortClip, 60, at (0.0), lasting (1.0));

        // A plug-in's element, its state a block JUCE writes in base 64 (Mixer.h: a plug-in's DEVICE).
        juce::MemoryBlock state;

        for (int i = 0; i < 3000; ++i)
            state.append (&i, 1);

        juce::PluginDescription testSynth;
        testSynth.name = "Test Synth";
        plugin = phazite::test::addPluginDevice (*song, tracks[2], testSynth, state);
    }

    // The long clip in a copy of the song whole.
    juce::ValueTree findNotesClip (const juce::ValueTree& whole) const
    {
        for (const auto& track : phazite::getTrackElements (whole))
            for (const auto& clip : track)
                if (clip.hasType (schema::CLIP) && phazite::readID (clip[schema::clipID]) == longClip.getRaw())
                    return clip;

        return {};
    }
};

std::optional<juce::MemoryBlock> readFrom (const phazite::SongPieces& pieces, const juce::String& name)
{
    if (const auto found = pieces.pieces.find (name); found != pieces.pieces.end())
        return found->second;

    return std::nullopt;
}

juce::String asPiece (const juce::ValueTree& tree)
{
    return phazite::writeElement (tree).toString();
}

juce::File getVersionsFolder (const TemporaryFolder& temporary)
{
    return temporary.folder.getChildFile ("Versions");
}

// The computer the tests' stores write as: the one the versions' history of a song uses (VersionsModel.h).
const juce::String thisComputer = phazite::getThisComputer();

// A branch as this computer's record of it.
phazite::BranchRecord makeBranch (const juce::String& name, phazite::TrackColourKey colour, const juce::String& head)
{
    phazite::BranchRecord branch;
    branch.id = juce::Uuid().toString();
    branch.name = name;
    branch.colour = colour;
    branch.head = head;
    branch.computer = thisComputer;
    branch.changed = 1000;
    return branch;
}
} // namespace

TEST_CASE ("A song in pieces joins again as it was, its children in their order")
{
    PiecesSong made;
    const auto state = phazite::test::copyWholeSong (*made.song);
    const auto pieces = phazite::splitSong (state);

    const auto joined =
        phazite::test::toTree (phazite::joinSong (pieces.song, [&pieces] (const juce::String& name) { return readFrom (pieces, name); }));
    REQUIRE (joined.isValid());
    CHECK (asPiece (joined) == asPiece (state));

    // A clip's many notes are runs of their own; a short clip's notes stay in its piece.
    int runs = 0;

    for (const auto& [name, piece] : pieces.pieces)
        if (piece.toString().startsWith ("<_run>"))
            ++runs;

    CHECK (runs >= 3);
    CHECK (runs <= 40);

    // A piece that can't be read: the song can't be.
    const auto missing = phazite::test::toTree (phazite::joinSong (pieces.song,
                                                                   [&pieces] (const juce::String& name) -> std::optional<juce::MemoryBlock>
                                                                   {
                                                                       if (pieces.pieces.at (name).toString().startsWith ("<_run>"))
                                                                           return std::nullopt;

                                                                       return readFrom (pieces, name);
                                                                   }));
    CHECK_FALSE (missing.isValid());
}

TEST_CASE ("The same song always makes the same pieces, whatever order its properties were set in")
{
    PiecesSong made;
    const auto state = phazite::test::copyWholeSong (*made.song);
    const auto first = phazite::splitSong (state);
    CHECK (phazite::splitSong (state).song == first.song);

    // A copy with each element's properties set again in the opposite order.
    auto reordered = state.createCopy();
    const std::function<void (juce::ValueTree)> reverse = [&reverse] (juce::ValueTree tree)
    {
        juce::NamedValueSet properties;

        for (int i = tree.getNumProperties(); --i >= 0;)
            properties.set (tree.getPropertyName (i), tree[tree.getPropertyName (i)]);

        tree.removeAllProperties (nullptr);

        for (const auto& property : properties)
            tree.setProperty (property.name, property.value, nullptr);

        for (const auto& child : tree)
            reverse (child);
    };

    reverse (reordered);
    CHECK (phazite::splitSong (reordered).song == first.song);

    // Each piece is named by what it holds.
    for (const auto& [name, piece] : first.pieces)
        CHECK (phazite::getPieceName (piece) == name);
}

TEST_CASE ("A plug-in's state is a piece of its own, in its bytes")
{
    PiecesSong made;
    const auto device = phazite::test::copyDevice (*made.song, made.plugin);
    const auto read = phazite::readBytes (device[schema::pluginState].toString());
    REQUIRE (read.has_value());
    const auto& state = *read;

    const auto pieces = phazite::splitSong (phazite::test::copyWholeSong (*made.song));
    const auto found = pieces.pieces.find (phazite::getPieceName (state));
    REQUIRE (found != pieces.pieces.end());
    CHECK (found->second == state);

    // And it comes back as the plug-in's state, as it was written.
    const auto joined =
        phazite::test::toTree (phazite::joinSong (pieces.song, [&pieces] (const juce::String& name) { return readFrom (pieces, name); }));
    const std::function<juce::ValueTree (const juce::ValueTree&)> findPlugin = [&findPlugin] (const juce::ValueTree& tree)
    {
        for (const auto& child : tree)
        {
            if (child.hasType (schema::DEVICE) && child[schema::deviceType].toString() == schema::deviceIsPlugin)
                return child;

            if (const auto inside = findPlugin (child); inside.isValid())
                return inside;
        }

        return juce::ValueTree();
    };

    CHECK (findPlugin (joined)[schema::pluginState].toString() == device[schema::pluginState].toString());
}

TEST_CASE ("A plug-in's parameters' values go in a piece beside its state, and come back apart from the song")
{
    PiecesSong made;
    const phazite::PluginParameterValues values { { made.plugin.getRaw(), { { "1", "Cutoff", 0.4f }, { "2", "Resonance", 0.25f } } } };
    const auto pieces = phazite::splitSong (phazite::test::copyWholeSong (*made.song), values);

    phazite::PluginParameterValues read;
    const auto joined = phazite::test::toTree (
        phazite::joinSong (pieces.song, [&pieces] (const juce::String& name) { return readFrom (pieces, name); }, &read));

    REQUIRE (read.count (made.plugin.getRaw()) == 1);
    const auto& parameters = read.at (made.plugin.getRaw());
    REQUIRE (parameters.size() == 2);
    CHECK (parameters[0].name == "Cutoff");
    CHECK (juce::approximatelyEqual (parameters[0].value, 0.4f));
    CHECK (parameters[1].id == "2");

    // They aren't part of the song.
    CHECK (asPiece (joined) == asPiece (phazite::test::copyWholeSong (*made.song)));
}

TEST_CASE ("A version stores only what changed, and a note changed in a long clip stores its run alone")
{
    TemporaryFolder temporary;
    PiecesSong made;
    phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);

    phazite::VersionRecord first;
    first.name = "First";
    first.saved = 1000;
    const auto firstPieces = phazite::splitSong (phazite::test::copyWholeSong (*made.song));
    const auto firstID = store.writeVersion (first, firstPieces);
    REQUIRE (firstID.isNotEmpty());
    const auto piecesAfterFirst = store.getPieces().getNumPieces();
    const auto sizeAfterFirst = store.getPieces().getSize();

    // One note in the middle of the long clip changes: its run, the clip, its track, the song and the version's record.
    const auto longNotes = phazite::getClipNotes (*made.song, made.longClip);
    REQUIRE (longNotes.size() > 2);
    phazite::setNoteVelocities (*made.song, { longNotes[longNotes.size() / 2].getRef() }, 7);

    phazite::VersionRecord second;
    second.parents.add (firstID);
    second.saved = 2000;
    const auto secondID = store.writeVersion (second, phazite::splitSong (phazite::test::copyWholeSong (*made.song)));
    REQUIRE (secondID.isNotEmpty());
    const auto added = store.getPieces().getNumPieces() - piecesAfterFirst;
    CHECK (added >= 5); // its run (two, if the note now ends one), the clip, the track, the song and the record
    CHECK (added <= 6);
    CHECK (store.getPieces().getSize() - sizeAfterFirst < 8000);

    // A note added among them changes one run (or two, where it ends one), not the runs after it.
    const auto piecesAfterSecond = store.getPieces().getNumPieces();
    addMidiNote (*made.song, made.longClip, 70, at (30.05), lasting (0.05));
    // And moved to the middle of the clip's notes, as a version from elsewhere can hold it: in the song whole.
    auto whole = phazite::test::copyWholeSong (*made.song);
    auto clip = made.findNotesClip (whole);
    REQUIRE (clip.isValid());
    clip.moveChild (clip.getNumChildren() - 1, clip.getNumChildren() / 2, nullptr);
    phazite::VersionRecord third;
    third.saved = 3000;
    REQUIRE (store.writeVersion (third, phazite::splitSong (whole)).isNotEmpty());
    CHECK (store.getPieces().getNumPieces() - piecesAfterSecond <= 6);

    // Both read back as they were saved, from a store opened again.
    phazite::VersionStore reopened (getVersionsFolder (temporary), thisComputer);
    const auto readFirst = reopened.readVersion (firstID);
    REQUIRE (readFirst.has_value());
    CHECK (readFirst->name == "First");
    CHECK (readFirst->song == firstPieces.song);
    CHECK (asPiece (phazite::test::toTree (reopened.readSong (readFirst->song)))
           == asPiece (phazite::test::toTree (
               phazite::joinSong (firstPieces.song, [&firstPieces] (const juce::String& name) { return readFrom (firstPieces, name); }))));

    const auto readSecond = reopened.readVersion (secondID);
    REQUIRE (readSecond.has_value());
    CHECK (readSecond->parents == juce::StringArray (firstID));
}

TEST_CASE ("A pack cut off midway leaves the store readable, and a damaged piece affects only its versions")
{
    TemporaryFolder temporary;
    PiecesSong made;
    const auto packs = getVersionsFolder (temporary).getChildFile ("pieces");
    juce::String firstID, secondID;

    {
        phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
        firstID = store.writeVersion ({}, phazite::splitSong (phazite::test::copyWholeSong (*made.song)));
        REQUIRE (firstID.isNotEmpty());
    }

    const auto firstPacks = packs.findChildFiles (juce::File::findFiles, false, "*.pack");
    REQUIRE (firstPacks.size() == 1);

    // A pack whose write was cut off: never read.
    {
        juce::MemoryBlock whole;
        REQUIRE (firstPacks[0].loadFileAsData (whole));
        REQUIRE (packs.getChildFile ("cut.pack").replaceWithData (whole.getData(), whole.getSize() / 2));
    }

    phazite::setChannelVolume (*made.song, made.tracks[1], -12.0f);

    {
        phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
        CHECK (store.readVersion (firstID).has_value());
        secondID = store.writeVersion ({}, phazite::splitSong (phazite::test::copyWholeSong (*made.song)));
        REQUIRE (secondID.isNotEmpty());
    }

    // The second version's own pieces are in a pack of their own: a byte of its pieces damaged, it can't be read, and the
    // first still can.
    juce::File secondPack;

    for (const auto& file : packs.findChildFiles (juce::File::findFiles, false, "*.pack"))
        if (file != firstPacks[0] && file.getFileName() != "cut.pack")
            secondPack = file;

    REQUIRE (secondPack.existsAsFile());
    juce::MemoryBlock bytes;
    REQUIRE (secondPack.loadFileAsData (bytes));
    static_cast<char*> (bytes.getData())[10] ^= 0x5a;
    REQUIRE (secondPack.replaceWithData (bytes.getData(), bytes.getSize()));

    phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
    const auto first = store.readVersion (firstID);
    REQUIRE (first.has_value());
    CHECK (phazite::test::toTree (store.readSong (first->song)).isValid());

    const auto second = store.readVersion (secondID);
    CHECK ((! second.has_value() || ! phazite::test::toTree (store.readSong (second->song)).isValid()));
}

TEST_CASE ("A version is written only if its pack reads back: a pack cut short under its own name is written again")
{
    TemporaryFolder temporary;
    const VersionsTime clock (juce::Time::currentTimeMillis()); // the same pieces at the same time: the same pack
    PiecesSong made;
    const auto packs = getVersionsFolder (temporary).getChildFile ("pieces");
    const auto pieces = phazite::splitSong (phazite::test::copyWholeSong (*made.song));
    juce::String id;

    {
        phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
        id = store.writeVersion ({}, pieces);
        REQUIRE (id.isNotEmpty());
    }

    // The pack as a write that failed midway once left it, in place under its name (a full disk, before writes were
    // checked): no store reads it.
    const auto found = packs.findChildFiles (juce::File::findFiles, false, "*.pack");
    REQUIRE (found.size() == 1);
    juce::MemoryBlock whole;
    REQUIRE (found[0].loadFileAsData (whole));
    REQUIRE (found[0].replaceWithData (whole.getData(), whole.getSize() / 2));

    {
        // The same version saved again: its pack is written again, whole, and the version reads.
        phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
        CHECK_FALSE (store.readVersion (id).has_value());
        CHECK (store.writeVersion ({}, pieces) == id);
        const auto version = store.readVersion (id);
        REQUIRE (version.has_value());
        CHECK (phazite::test::toTree (store.readSong (version->song)).isValid());
    }

    CHECK (found[0].getSize() == (juce::int64) whole.getSize());
    CHECK (packs.findChildFiles (juce::File::findFiles, false).size() == 1); // and nothing left beside it

    // Where the pack can't be put in place (a folder of its name is in the way), the write says so: no version, never one
    // that can't be read.
    REQUIRE (found[0].deleteFile());
    REQUIRE (found[0].createDirectory().wasOk());
    REQUIRE (found[0].getChildFile ("In the way").replaceWithText ("in the way"));

    phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
    const auto written = store.writeVersion ({}, pieces);
    CHECK (written.isEmpty());
    CHECK_FALSE (store.readVersion (id).has_value());
    CHECK (packs.findChildFiles (juce::File::findFiles, false).isEmpty()); // nothing half written left beside it
}

TEST_CASE ("The branches and the current one are kept, each computer's record of a branch in its file")
{
    TemporaryFolder temporary;
    phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
    CHECK (store.readBranches().empty());
    CHECK (store.readCurrentBranch().isEmpty());

    const auto main = makeBranch ("Main", phazite::TrackColourKey::skyBlue, "abc");
    auto idea = makeBranch ("Idea 2", phazite::TrackColourKey::bluishGreen, "def");
    idea.working = "123";
    REQUIRE (store.writeBranch (main));
    REQUIRE (store.writeBranch (idea));
    REQUIRE (store.writeCurrentBranch (idea.id));

    // Each in a file of this computer's, the song left on one in this computer's own folder.
    CHECK (
        getVersionsFolder (temporary).getChildFile ("branches").getChildFile (main.id).getChildFile (thisComputer + ".xml").existsAsFile());
    CHECK (getVersionsFolder (temporary).getChildFile ("local").getChildFile (thisComputer).getChildFile ("working.xml").existsAsFile());

    phazite::VersionStore reopened (getVersionsFolder (temporary), thisComputer);
    const auto branches = reopened.readBranches();
    REQUIRE (branches.size() == 2);
    CHECK (std::count (branches.begin(), branches.end(), main) == 1);
    CHECK (std::count (branches.begin(), branches.end(), idea) == 1);
    CHECK (reopened.readCurrentBranch() == idea.id);

    // A branch written again replaces its file, and the song left on it goes once it is the current branch again.
    auto moved = main;
    moved.head = "xyz";
    auto entered = idea;
    entered.working = {};
    REQUIRE (reopened.writeBranch (moved));
    REQUIRE (reopened.writeBranch (entered));
    const auto again = reopened.readBranches();
    CHECK (again.size() == 2);
    CHECK (std::count (again.begin(), again.end(), moved) == 1);
    CHECK (std::count (again.begin(), again.end(), entered) == 1);

    // Another computer's record of the same branch is a file of its own, which this one never writes: its song left there
    // isn't this computer's to see.
    phazite::VersionStore elsewhere (getVersionsFolder (temporary), "another-computer");
    auto theirs = main;
    theirs.computer = "another-computer";
    theirs.head = "uvw";
    theirs.working = "456";
    REQUIRE (elsewhere.writeBranch (theirs));

    const auto all = reopened.readBranches();
    CHECK (all.size() == 3);
    CHECK (std::count (all.begin(), all.end(), moved) == 1);
    CHECK (std::any_of (all.begin(), all.end(), [] (const phazite::BranchRecord& record)
                        { return record.computer == "another-computer" && record.head == "uvw" && record.working.isEmpty(); }));
}

TEST_CASE (
    "Each computer's records of a branch make one branch: the last version that follows the others', or this computer's with the others' as lines of their own")
{
    std::map<juce::String, phazite::VersionRecord> versions;

    const auto add = [&versions] (const char* id, juce::StringArray parents)
    {
        phazite::VersionRecord record;
        record.id = id;
        record.parents = std::move (parents);
        versions.emplace (record.id, record);
    };

    add ("a", {});
    add ("b", { "a" });
    add ("c", { "b" });
    add ("d", { "b" });

    const auto record = [] (const char* computer, const char* head, juce::int64 changed, const char* name)
    {
        auto branch = makeBranch (name, phazite::TrackColourKey::vermilion, head);
        branch.id = "branch";
        branch.computer = computer;
        branch.changed = changed;
        return branch;
    };

    SUBCASE ("One computer's last version follows the other's: that one, with the newest name")
    {
        const auto joined =
            phazite::joinBranchRecords ({ record ("me", "b", 10, "main"), record ("them", "c", 20, "trunk") }, versions, "me");
        REQUIRE (joined.size() == 1);
        CHECK (joined[0].head == "c");
        CHECK (joined[0].name == "trunk");
        CHECK (joined[0].divergent.isEmpty());
        CHECK (joined[0].computer == "me");
    }

    SUBCASE ("The lines went their own ways: this computer's, with the other's as divergent")
    {
        const auto joined =
            phazite::joinBranchRecords ({ record ("me", "c", 10, "main"), record ("them", "d", 5, "main") }, versions, "me");
        REQUIRE (joined.size() == 1);
        CHECK (joined[0].head == "c");
        CHECK (joined[0].divergent == juce::StringArray ("d"));
    }

    SUBCASE ("A computer with no record of it: the newest record's line, with the other's as divergent")
    {
        const auto joined =
            phazite::joinBranchRecords ({ record ("one", "c", 10, "main"), record ("two", "d", 30, "main") }, versions, "me");
        REQUIRE (joined.size() == 1);
        CHECK (joined[0].head == "d");
        CHECK (joined[0].divergent == juce::StringArray ("c"));
    }
}

TEST_CASE ("A branch's name is kept as typed, spaces and all, in its record's file, which is named by its id")
{
    TemporaryFolder temporary;
    phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
    auto branch = makeBranch ("Half time  feel / take 2", phazite::TrackColourKey::vermilion, "a");
    REQUIRE (store.writeBranch (branch));

    const auto read = store.readBranches();
    REQUIRE (read.size() == 1);
    CHECK (read[0].name == "Half time  feel / take 2");
    CHECK (read[0].id == branch.id);
    CHECK (read[0].others.isEmpty());
    CHECK (getVersionsFolder (temporary).getChildFile ("branches").getChildFile (branch.id).isDirectory());
}

TEST_CASE ("A branch's name read from a record anyone may have written is made as a typed one is, and is never empty")
{
    std::map<juce::String, phazite::VersionRecord> versions;
    phazite::VersionRecord version;
    version.id = "a";
    versions.emplace (version.id, version);

    auto broken = makeBranch ("Verse\nidea\t2" + juce::String::repeatedString ("x", 200), phazite::TrackColourKey::vermilion, "a");
    auto empty = makeBranch (juce::String::charToString (0x200b) + "  ", phazite::TrackColourKey::blue, "a");
    const auto joined = phazite::joinBranchRecords ({ broken, empty }, versions, thisComputer);
    REQUIRE (joined.size() == 2);

    for (const auto& branch : joined)
    {
        if (branch.id == broken.id)
        {
            CHECK (branch.name.startsWith ("Verse idea 2xxx"));
            CHECK (branch.name.length() == phazite::maxBranchName);
        }
        else
        {
            CHECK (branch.name == "branch");
        }
    }
}

TEST_CASE ("A branch's log on this computer keeps each move of its last version, and leaves out a line a crash cut off")
{
    TemporaryFolder temporary;
    phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
    REQUIRE (store.logBranchMove ("branch", {}, "a", "branch", "Half time"));
    REQUIRE (store.logBranchMove ("branch", "a", "b", "commit", "Half time"));
    REQUIRE (store.logBranchMove ("branch", "b", "c", "merge", "Half time  idea"));
    REQUIRE (store.logBranchMove ("branch", "c", {}, "delete", "Half time idea", "song"));

    // A line cut off midway by a crash.
    const auto log =
        getVersionsFolder (temporary).getChildFile ("local").getChildFile (thisComputer).getChildFile ("logs").getChildFile ("branch");
    REQUIRE (log.appendText ("123 c d com", false, false));

    const auto moves = store.readBranchLog ("branch");
    REQUIRE (moves.size() == 4);
    CHECK (moves[0].from.isEmpty());
    CHECK (moves[0].to == "a");
    CHECK (moves[0].why == "branch");
    CHECK (moves[0].name == "Half time");
    CHECK (moves[0].song.isEmpty());
    CHECK (moves[1].from == "a");
    CHECK (moves[2].to == "c");
    CHECK (moves[2].why == "merge");
    CHECK (moves[2].name == "Half time idea"); // made as a typed name is
    CHECK (moves[2].time > 0);
    CHECK (moves[3].to.isEmpty());
    CHECK (moves[3].why == "delete");
    CHECK (moves[3].song == "song");

    // A move logged after the line a crash cut off is a line of its own, read whole, not run into it.
    REQUIRE (store.logBranchMove ("branch", "d", "e", "commit", "After the crash"));
    const auto after = store.readBranchLog ("branch");
    REQUIRE (after.size() == 5);
    CHECK (after[4].from == "d");
    CHECK (after[4].to == "e");
    CHECK (after[4].name == "After the crash");

    // A name anyone wrote into a log is made as a typed one is.
    REQUIRE (log.appendText ("124 e f commit - Verse\tidea  2\n", false, false));
    CHECK (store.readBranchLog ("branch").back().name == "Verse idea 2");

    // Every computer's logs, read together, say whose and of which branch.
    phazite::VersionStore elsewhere (getVersionsFolder (temporary), "elsewhere");
    REQUIRE (elsewhere.logBranchMove ("other", {}, "x", "branch", "Theirs"));
    const auto every = store.readEveryLog();
    REQUIRE (every.size() == 7);
    CHECK (std::count_if (every.begin(), every.end(), [] (const phazite::BranchMove& move)
                          { return move.branch == "other" && move.computer == "elsewhere" && move.name == "Theirs"; })
           == 1);
}

TEST_CASE ("The audio files a song plays are hashed once, and again once they change")
{
    TemporaryFolder temporary;
    const auto project = temporary.folder.getChildFile ("Project");
    const auto file = project.getChildFile ("Audio").getChildFile ("Take 1.wav");
    REQUIRE (file.getParentDirectory().createDirectory());
    REQUIRE (file.replaceWithText ("not really audio"));

    phazite::VersionStore store (project.getChildFile ("Versions"), thisComputer);
    const auto hashed = store.hashFiles ({ "Audio/Take 1.wav", "Audio/Missing.wav" }, project);
    REQUIRE (hashed.size() == 1);
    CHECK (hashed[0].path == "Audio/Take 1.wav");
    CHECK (hashed[0].size == file.getSize());
    CHECK (hashed[0].sha256 == juce::SHA256 (file).toHexString());
    CHECK (project.getChildFile ("Versions").getChildFile ("local").getChildFile (thisComputer).getChildFile ("files.xml").existsAsFile());

    REQUIRE (file.replaceWithText ("now longer than it was"));
    file.setLastModificationTime (juce::Time::getCurrentTime() + juce::RelativeTime::seconds (10.0));
    const auto again = store.hashFiles ({ "Audio/Take 1.wav" }, project);
    REQUIRE (again.size() == 1);
    CHECK (again[0].sha256 == juce::SHA256 (file).toHexString());
    CHECK (again[0].sha256 != hashed[0].sha256);
}

TEST_CASE ("The audio files a song plays are found in its clips and its devices' sounds")
{
    // As a song's elements hold them (Schema.h): an audio clip's file, and a drum sampler's pad's.
    const juce::ValueTree song (
        schema::PHAZITE, {},
        { juce::ValueTree (
            schema::TRACKS, {},
            { juce::ValueTree (
                schema::TRACK, { { schema::trackID, 2 } },
                { juce::ValueTree (
                      schema::CLIP,
                      { { schema::clipID, 3 }, { schema::clipKind, schema::clipIsAudio }, { schema::clipFile, "Audio/Vocal.wav" } }),
                  juce::ValueTree (schema::DEVICE, { { schema::deviceID, 4 } },
                                   { juce::ValueTree (schema::SOUNDS, { { schema::getPadSoundFile (2), "Audio/Snare.wav" },
                                                                        { schema::getPadSound (3), "808 Kick" } }) }) }) }) });

    const auto paths = phazite::findAudioFilePaths (song);
    CHECK (paths.contains ("Audio/Vocal.wav"));
    CHECK (paths.contains ("Audio/Snare.wav"));
    CHECK (paths.size() == 2);
}

TEST_CASE ("The audio files found in a song's state are those found in its tree, each once")
{
    // As a save's version and the unused audio's look find them (VersionHistory.cpp), from the state with no tree written: an
    // audio clip's file and its alias's, a drum sampler's pad's on a track (among the default kit's factory sounds, which are no
    // files) and a sampler's in an instrument container's chain; then the song with the clip and its alias taken out.
    phazite::test::TestSong s;
    auto* found = phazite::findSong (s.context);
    REQUIRE (found != nullptr);
    auto& song = *found;
    const auto drumsTrack = s.addTrack ("Drums"), keysTrack = s.addTrack ("Keys"), vocalTrack = s.addTrack ("Vocal");
    const auto drums = s.setInstrument (drumsTrack, phazite::devices::DrumSampler::typeID);
    const auto clip = s.addAudioClip (vocalTrack, writeSound (s.getSoundsFolder().getChildFile ("Vocal.wav"), 0.1), 0.0);
    const auto kick = writeSound (s.getSoundsFolder().getChildFile ("Kick.wav"), 0.1);
    const auto pluck = writeSound (s.getSoundsFolder().getChildFile ("Pluck.wav"), 0.1);

    {
        const phazite::UndoStep step (song, "Sounds");
        REQUIRE (phazite::setPadSound (song, drums, 36, kick));
        const auto container = phazite::addInstrumentContainer (song, keysTrack);
        REQUIRE (container.isValid());
        const auto sampler =
            phazite::test::addOwnDeviceToChain (song, phazite::getChains (song, container).front(), phazite::devices::Sampler::typeID);
        REQUIRE (phazite::setSampleFile (song, sampler, pluck));
        REQUIRE (! phazite::copyClips (song, { clip }, true).empty());
    }

    const auto asSet = [] (const juce::StringArray& paths) { return std::set<juce::String> (paths.begin(), paths.end()); };
    const auto check = [&asSet, &song]
    {
        const auto state = phazite::getSongState (song);
        const auto fromState = phazite::findAudioFilePaths (state);
        const auto fromTree = phazite::findAudioFilePaths (phazite::writeElementTree (state));
        CHECK (asSet (fromState) == asSet (fromTree));
        CHECK (fromState.size() == (int) asSet (fromState).size()); // each once
        return fromState;
    };

    const auto all = check();
    CHECK (all.size() == 3);

    {
        const phazite::UndoStep step (song, "Take Out");
        phazite::deleteClips (song, phazite::getAliasClips (song, clip), false);
    }

    CHECK (check().size() == 2);
}

namespace
{
// A pack's bytes as PieceStore.h lays them out: where its index starts, and how many entries it has, each of 56 bytes.
struct PackBytes
{
    juce::MemoryBlock bytes;
    size_t indexStart = 0;
    juce::uint32 count = 0;

    explicit PackBytes (const juce::File& file)
    {
        REQUIRE (file.loadFileAsData (bytes));
        const auto* end = static_cast<const char*> (bytes.getData()) + bytes.getSize() - 32;
        count = juce::ByteOrder::littleEndianInt (end);
        indexStart = (size_t) juce::ByteOrder::littleEndianInt64 (end + 4);
    }

    char* findEntry (const juce::String& name)
    {
        for (juce::uint32 i = 0; i < count; ++i)
            if (auto* entry = static_cast<char*> (bytes.getData()) + indexStart + (size_t) i * 56;
                juce::String::toHexString (entry, 32, 0) == name)
                return entry;

        return nullptr;
    }

    // Its name: the SHA-256 of its index and its writer (the 16 bytes before the closing mark).
    juce::String getIndexName() const
    {
        juce::MemoryBlock named (static_cast<const char*> (bytes.getData()) + indexStart, (size_t) count * 56);
        named.append (static_cast<const char*> (bytes.getData()) + bytes.getSize() - 20, 16);
        return juce::SHA256 (named.getData(), named.getSize()).toHexString();
    }
};
} // namespace

TEST_CASE ("A pack whose index doesn't hash to its name is left out, and a size no piece of its length could have is refused")
{
    TemporaryFolder temporary;
    PiecesSong made;
    const auto pieces = phazite::splitSong (phazite::test::copyWholeSong (*made.song));
    juce::String id;

    {
        phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
        id = store.writeVersion ({}, pieces);
        REQUIRE (id.isNotEmpty());
    }

    const auto folder = getVersionsFolder (temporary).getChildFile ("pieces");
    const auto pack = folder.findChildFiles (juce::File::findFiles, false, "*.pack")[0];
    PackBytes changed (pack);
    auto* entry = changed.findEntry (id);
    REQUIRE (entry != nullptr);

    SUBCASE ("A damaged index: none of the pack is read")
    {
        entry[33] ^= 0x01; // where the version's piece starts, one bit off
        REQUIRE (pack.replaceWithData (changed.bytes.getData(), changed.bytes.getSize()));

        phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
        CHECK (store.getPieces().getNumPieces() == 0);
        CHECK (! store.readVersion (id).has_value());
    }

    SUBCASE ("An index that says a piece holds 4 GB: the piece isn't read, nor anything allocated for it, and the rest is")
    {
        const juce::uint32 huge = 0xffffffffu;
        std::memcpy (entry + 44, &huge, sizeof (huge));
        REQUIRE (pack.deleteFile());
        REQUIRE (folder.getChildFile (changed.getIndexName() + ".pack").replaceWithData (changed.bytes.getData(), changed.bytes.getSize()));

        phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
        CHECK (store.getPieces().has (id));
        CHECK (! store.getPieces().read (id).has_value());
        CHECK (! store.readVersion (id).has_value());
        CHECK (phazite::test::toTree (store.readSong (pieces.song)).isValid());
    }

    SUBCASE ("An index that says a piece is empty, or starts where no file reaches: that piece is left out, and the rest is read")
    {
        SUBCASE ("Empty")
        {
            const juce::uint32 none = 0;
            std::memcpy (entry + 40, &none, sizeof (none));
        }

        SUBCASE ("Starting too far to count from")
        {
            const auto tooFar = std::numeric_limits<juce::int64>::max();
            std::memcpy (entry + 32, &tooFar, sizeof (tooFar));
        }

        REQUIRE (pack.deleteFile());
        REQUIRE (folder.getChildFile (changed.getIndexName() + ".pack").replaceWithData (changed.bytes.getData(), changed.bytes.getSize()));

        phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
        CHECK (! store.getPieces().has (id));
        CHECK (! store.readVersion (id).has_value());
        CHECK (phazite::test::toTree (store.readSong (pieces.song)).isValid());
    }
}

TEST_CASE ("A branch's file keeps what this build doesn't know when the branch is written again")
{
    TemporaryFolder temporary;
    phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
    const auto main = makeBranch ("main", phazite::TrackColourKey::skyBlue, "abc");
    REQUIRE (store.writeBranch (main));

    // A field a later Phazite added to the file.
    const auto file = getVersionsFolder (temporary).getChildFile ("branches").getChildFile (main.id).getChildFile (thisComputer + ".xml");
    auto xml = juce::parseXML (file);
    REQUIRE (xml != nullptr);
    xml->setAttribute ("laterField", "kept");
    REQUIRE (xml->writeTo (file));

    const auto read = store.readBranches();
    REQUIRE (read.size() == 1);
    CHECK (read[0].others["laterField"] == juce::var ("kept"));

    auto renamed = read[0];
    renamed.name = "trunk";
    REQUIRE (store.writeBranch (renamed));

    const auto again = juce::parseXML (file);
    REQUIRE (again != nullptr);
    CHECK (again->getStringAttribute ("name") == "trunk");
    CHECK (again->getStringAttribute ("laterField") == "kept");
}

TEST_CASE ("A branch's colour is kept as the palette's word; a word in another case reads as its key, and one of no colour as gray")
{
    TemporaryFolder temporary;
    phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
    const auto main = makeBranch ("main", phazite::TrackColourKey::skyBlue, "abc");
    REQUIRE (store.writeBranch (main));

    const auto file = getVersionsFolder (temporary).getChildFile ("branches").getChildFile (main.id).getChildFile (thisComputer + ".xml");
    auto xml = juce::parseXML (file);
    REQUIRE (xml != nullptr);
    CHECK (xml->getStringAttribute ("colour") == "skyBlue");

    // As another computer's Phazite, or a person, could write it (docs/versions-format.md).
    const auto readAs = [&] (const juce::String& word)
    {
        xml->setAttribute ("colour", word);
        REQUIRE (xml->writeTo (file));
        const auto read = store.readBranches();
        REQUIRE (read.size() == 1);
        return read[0].colour;
    };

    CHECK (readAs ("VERMILION") == phazite::TrackColourKey::vermilion);
    CHECK (readAs ("magenta") == phazite::TrackColourKey::gray);
    CHECK (readAs ("") == phazite::TrackColourKey::gray);
}

TEST_CASE ("Where two lines parted is found by the graph, whatever the computers' clocks said")
{
    std::map<juce::String, phazite::VersionRecord> versions;

    const auto add = [&versions] (const char* id, juce::int64 saved, juce::StringArray parents)
    {
        phazite::VersionRecord record;
        record.id = id;
        record.saved = saved;
        record.parents = std::move (parents);
        versions.emplace (record.id, record);
    };

    SUBCASE ("A version saved on a computer whose clock was behind")
    {
        add ("x", 2000, {});
        add ("y", 1000, { "x" }); // after x, though its clock says before
        add ("a", 3000, { "y" });
        add ("b", 3100, { "y" });
        CHECK (phazite::findMergeBase (versions, "a", "b") == "y");
        CHECK (phazite::findMergeBase (versions, "b", "a") == "y");
        CHECK (phazite::findMergeBase (versions, "a", "y") == "y");
    }

    SUBCASE ("Merges that crossed: of the two best, the one saved last, the same both ways")
    {
        add ("x", 10, {});
        add ("a1", 30, { "x" });
        add ("b1", 20, { "x" });
        add ("a2", 50, { "a1", "b1" });
        add ("b2", 60, { "b1", "a1" });
        CHECK (phazite::findMergeBase (versions, "a2", "b2") == "a1");
        CHECK (phazite::findMergeBase (versions, "b2", "a2") == "a1");
    }

    SUBCASE ("No common line")
    {
        add ("x", 10, {});
        add ("z", 20, {});
        CHECK (phazite::findMergeBase (versions, "x", "z").isEmpty());
    }
}

TEST_CASE ("A history whose current branch is gone opens on the branch made first")
{
    TemporaryFolder temporary;
    auto song = phazite::createSong (temporary.folder.getChildFile ("Song.phazite"));
    const auto firstPieces = phazite::splitSong (phazite::test::copyWholeSong (*song));
    const auto firstState = phazite::getSongState (*song);
    phazite::test::changeSongInStep (*song);
    const auto laterPieces = phazite::splitSong (phazite::test::copyWholeSong (*song));
    phazite::VersionStore store (temporary.folder.getChildFile ("Versions"), thisComputer);

    phazite::VersionRecord first, later;
    first.saved = 1000;
    first.branch = "first";
    later.saved = 2000;
    later.branch = "later";
    const auto firstID = store.writeVersion (first, firstPieces), laterID = store.writeVersion (later, laterPieces);

    // Written in the other order, and named so that the folder lists the later one first.
    auto laterBranch = makeBranch ("a-later", phazite::TrackColourKey::vermilion, laterID),
         firstBranch = makeBranch ("b-first", phazite::TrackColourKey::blue, firstID);
    laterBranch.id = "later";
    firstBranch.id = "first";
    REQUIRE (store.writeBranch (laterBranch));
    REQUIRE (store.writeBranch (firstBranch));
    REQUIRE (store.writeCurrentBranch ("gone"));

    phazite::VersionHistory history (*song, {});
    REQUIRE (dispatchMessagesUntil ([&history] { return ! history.isReading() && ! history.isBusy(); }, versionHistoryTimeout));
    REQUIRE (history.findCurrentBranch() != nullptr);
    CHECK (history.findCurrentBranch()->id == "first");

    // And the changes are listed against that branch's last version.
    REQUIRE (history.getLastVersionState() != nullptr);
    CHECK (phazite::findChanges (firstState, *history.getLastVersionState()).empty());
    CHECK_FALSE (phazite::findChanges (phazite::getSongState (*song), *history.getLastVersionState()).empty());
}

TEST_CASE ("A piece names what it holds, so a song with one that can't be read joins as far as it can, around a stand-in")
{
    PiecesSong made;
    const auto pieces = phazite::splitSong (phazite::test::copyWholeSong (*made.song));
    const auto shortClip = "CLIP:" + juce::String ((juce::int64) made.shortClip.getRaw());

    // The short clip's piece, found by what its reference says of it, as a tool would without reading it.
    juce::String shortClipPiece;

    for (const auto& [name, piece] : pieces.pieces)
        for (const auto& reference : phazite::findReferences (piece))
            if (reference.what == shortClip)
                shortClipPiece = reference.piece;

    REQUIRE (shortClipPiece.isNotEmpty());

    const auto withoutIt = [&] (const juce::String& name) -> std::optional<juce::MemoryBlock>
    { return name == shortClipPiece ? std::nullopt : readFrom (pieces, name); };

    // Whole or not at all; or, asked for as much as can be read, with a stand-in of its type and key in its place.
    CHECK_FALSE (phazite::test::toTree (phazite::joinSong (pieces.song, withoutIt)).isValid());

    std::vector<phazite::MissingPiece> missing;
    const auto joined = phazite::test::toTree (phazite::joinSong (pieces.song, withoutIt, nullptr, &missing));
    REQUIRE (joined.isValid());
    REQUIRE (missing.size() == 1);
    CHECK (missing[0].piece == shortClipPiece);
    CHECK (missing[0].path[missing[0].path.size() - 1] == shortClip);
    CHECK (missing[0].path.contains ("TRACK:" + juce::String ((juce::int64) made.tracks[1].getRaw())));

    // The song changed since, both clips renamed: made like what was read, the long clip goes back, and the one that
    // couldn't be read stays as it is now. No stand-in is left in the song.
    for (const auto clip : { made.longClip, made.shortClip })
    {
        auto renamed = *phazite::getClipValue (*made.song, clip);
        renamed.name = "Changed";
        phazite::setClip (*made.song, renamed);
    }

    phazite::makeSongLike (*made.song, joined);

    CHECK (phazite::getClipValue (*made.song, made.longClip)->name == "Long");
    CHECK (phazite::getClipValue (*made.song, made.shortClip)->name == "Changed");
    CHECK_FALSE (
        phazite::writeElement (phazite::test::copyWholeSong (*made.song)).toString().contains (schema::versions::missing.toString()));
}

TEST_CASE ("Many packs are joined into one, every piece still read")
{
    TemporaryFolder temporary;
    PiecesSong made;
    std::vector<juce::String> ids;

    {
        phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);

        for (int i = 0; i < 5; ++i)
        {
            phazite::setChannelVolume (*made.song, made.tracks[1], -1.0f - (float) i);
            ids.push_back (store.writeVersion ({}, phazite::splitSong (phazite::test::copyWholeSong (*made.song))));
        }

        CHECK (store.getPieces().getNumPacks() == 5);
        const auto numPieces = store.getPieces().getNumPieces();
        REQUIRE (store.getPieces().joinPacks());
        CHECK (store.getPieces().getNumPacks() == 1);
        CHECK (store.getPieces().getNumPieces() == numPieces);

        for (const auto& id : ids)
        {
            const auto version = store.readVersion (id);
            REQUIRE (version.has_value());
            CHECK (phazite::test::toTree (store.readSong (version->song)).isValid());
        }
    }

    const auto packs = getVersionsFolder (temporary).getChildFile ("pieces").findChildFiles (juce::File::findFiles, false);
    CHECK (packs.size() == 1);

    phazite::VersionStore reopened (getVersionsFolder (temporary), thisComputer);
    CHECK (reopened.getPieces().getNumPacks() == 1);
    CHECK (reopened.readVersion (ids.back()).has_value());
}

TEST_CASE ("Commits' messages edited on each computer are kept apart and read together, the newest for each commit")
{
    TemporaryFolder temporary;
    phazite::VersionStore here (getVersionsFolder (temporary), thisComputer), there (getVersionsFolder (temporary), "elsewhere");

    REQUIRE (here.writeMessage ("one", { "Mine", "A note", 2000 }));
    REQUIRE (here.writeMessage ("two", { "Mine too", {}, 1000 }));
    REQUIRE (there.writeMessage ("two", { "Theirs", "Later", 3000 }));
    REQUIRE (there.writeMessage ("one", { "Older", {}, 500 }));
    REQUIRE (here.writeMessage ("one", { "Mine again", {}, 2500 })); // replaces this computer's own

    const auto messages = here.readMessages();
    REQUIRE (messages.size() == 2);
    CHECK (messages.at ("one") == phazite::MessageEdit { "Mine again", {}, 2500 });
    CHECK (messages.at ("two") == phazite::MessageEdit { "Theirs", "Later", 3000 });
    CHECK (getVersionsFolder (temporary).getChildFile ("messages").findChildFiles (juce::File::findFiles, false).size() == 2);
}

TEST_CASE ("The store's records are read as a project file is: one damaged so is left out, and one written whole again is moved "
           "aside, never written over")
{
    // Each damaged as JUCE's parser took it and Phazite's reader of XML (XmlReader.h) doesn't: an end tag of another element,
    // an entity XML doesn't define, something after the element.
    TemporaryFolder temporary;
    const auto versions = getVersionsFolder (temporary);
    phazite::VersionStore store (versions, thisComputer);
    auto main = makeBranch ("Main", phazite::TrackColourKey::skyBlue, "abc");
    auto idea = makeBranch ("Idea", phazite::TrackColourKey::bluishGreen, "def");
    main.working = "111";
    idea.working = "222";
    REQUIRE (store.writeBranch (main));
    REQUIRE (store.writeBranch (idea));
    REQUIRE (store.writeMessage ("one", { "Mine", "A note", 2000 }));
    REQUIRE (store.areRecordsWhole());

    const auto damage = [] (const juce::File& file, const juce::String& from, const juce::String& to)
    {
        const auto text = file.loadFileAsString();
        REQUIRE (text.contains (from));
        REQUIRE (file.replaceWithText (text.replace (from, to)));
    };

    SUBCASE ("A branch's record: left out, and the records not whole")
    {
        const auto record = versions.getChildFile ("branches").getChildFile (idea.id).getChildFile (thisComputer + ".xml");
        damage (record, "/>", "></BRANCHES>");
        const auto branches = store.readBranches();
        REQUIRE (branches.size() == 1);
        CHECK (branches.front().id == main.id);
        CHECK_FALSE (store.areRecordsWhole());
    }

    SUBCASE ("working.xml: read as holding nothing, then moved aside as a branch is left, the records not whole")
    {
        const auto working = store.getLocalFolder().getChildFile ("working.xml");
        damage (working, "</WORKING>", "</WORKING>left over");
        const auto damaged = working.loadFileAsString();
        CHECK_FALSE (store.areRecordsWhole());

        for (const auto& branch : store.readBranches())
            CHECK (branch.working.isEmpty());

        // A song left on main again: the damaged file kept beside, as it was, and nothing a sweep could let go of.
        main.working = "333";
        REQUIRE (store.writeBranch (main));
        const auto aside = working.getSiblingFile ("working.unread");
        CHECK (aside.loadFileAsString() == damaged);
        CHECK_FALSE (store.areRecordsWhole());
        const auto branches = store.readBranches();
        CHECK (std::any_of (branches.begin(), branches.end(),
                            [&main] (const phazite::BranchRecord& branch) { return branch.id == main.id && branch.working == "333"; }));
    }

    SUBCASE ("This computer's messages: read as none, then moved aside as one is edited")
    {
        const auto file = versions.getChildFile ("messages").getChildFile (thisComputer + ".xml");
        damage (file, "A note", "A &note;");
        const auto damaged = file.loadFileAsString();
        CHECK (store.readMessages().empty());
        CHECK (store.forgetMessages ({ "one" })); // nothing it can tell to take out: left as it is
        CHECK (file.loadFileAsString() == damaged);

        REQUIRE (store.writeMessage ("two", { "Two", {}, 3000 }));
        CHECK (file.getSiblingFile (thisComputer + ".unread").loadFileAsString() == damaged);
        const auto messages = store.readMessages();
        REQUIRE (messages.size() == 1);
        CHECK (messages.at ("two") == phazite::MessageEdit { "Two", {}, 3000 });
    }

    SUBCASE ("A record that holds nothing, as a power loss leaves one, is written over")
    {
        const auto working = store.getLocalFolder().getChildFile ("working.xml");
        REQUIRE (working.replaceWithText ("\n"));
        main.working = "444";
        REQUIRE (store.writeBranch (main));
        CHECK_FALSE (working.getSiblingFile ("working.unread").exists());
        CHECK (store.areRecordsWhole());
    }
}

TEST_CASE ("A piece's references are read as the piece is joined, and one refused that names pieces says so")
{
    PiecesSong made;
    const auto pieces = phazite::splitSong (phazite::test::copyWholeSong (*made.song));
    const auto& song = pieces.pieces.at (pieces.song);
    auto unknown = true;
    const auto references = phazite::findReferences (song, &unknown);
    CHECK_FALSE (references.empty());
    CHECK_FALSE (unknown);

    // Something after its element, which JUCE's parser passed over: nothing it can tell, and that it names pieces all the same.
    auto damaged = song;
    damaged.append ("<x/>", 4);
    CHECK (phazite::findReferences (damaged, &unknown).empty());
    CHECK (unknown);

    // A text that isn't a piece's (a plug-in's state, say) names nothing, and nothing unknown.
    const juce::String state ("<state a=\"&nbsp;\"/>");
    CHECK (phazite::findReferences ({ state.toRawUTF8(), state.getNumBytesAsUTF8() }, &unknown).empty());
    CHECK_FALSE (unknown);
}

TEST_CASE ("Local History is this computer's list of snapshots, oldest first, a line cut off midway left out")
{
    TemporaryFolder temporary;
    const VersionsTime clock (3000);
    phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);
    CHECK (store.readSnapshots().empty());

    const std::vector<phazite::Snapshot> snapshots { { 1000, "main", "aaaa", "auto" }, { 2000, "idea", "bbbb", "restore" } };
    REQUIRE (store.writeSnapshots (snapshots));
    CHECK (store.readSnapshots() == snapshots);

    // A crash mid-line: the last line, without its end, is left out.
    const auto file = store.getLocalFolder().getChildFile ("history");
    REQUIRE (file.appendText ("3000 main cc", false, false, nullptr));
    CHECK (store.readSnapshots() == snapshots);
}

TEST_CASE ("A snapshot in Local History with a time no clock gave is passed over")
{
    // Known bug 307: a time past the year 3000 reached the Versions view, where writing its day ended Phazite on Windows.
    TemporaryFolder temporary;
    const juce::int64 now = 1'800'000'000'000; // in 2027
    phazite::VersionStore store (getVersionsFolder (temporary), thisComputer);

    const std::vector<phazite::Snapshot> snapshots { { now - 1000, "main", "aaaa", "auto" } };
    REQUIRE (store.writeSnapshots (snapshots));

    const auto file = store.getLocalFolder().getChildFile ("history");
    REQUIRE (file.appendText ("32503680000000 main bbbb auto\n" // the year 3000
                              "9223372036854775807 main cccc auto\n"
                              "-1 main dddd auto\n",
                              false, false, nullptr));

    {
        const VersionsTime clock (now);
        CHECK (store.readSnapshots() == snapshots);
    }

    // With the computer's clock set back to 2014, as a flat battery leaves it, the snapshots from before are still there.
    const VersionsTime setBack (1'400'000'000'000);
    CHECK (store.readSnapshots() == snapshots);
}

TEST_CASE ("A join copies every piece of the packs it rewrites from a copy it read, never trusting one elsewhere it didn't")
{
    // A join whose delete another program stopped leaves its old pack A = {x} beside the joined J = {x, z}; x is damaged in
    // J. The next join rewrites A (all of it in J too): x comes from A's good copy, not left to J's.
    TemporaryFolder temporary;
    const auto folder = temporary.folder.getChildFile ("pieces");
    const auto makePiece = [] (const juce::String& text)
    {
        const juce::MemoryBlock bytes (text.toRawUTF8(), text.getNumBytesAsUTF8());
        return std::pair { phazite::getPieceName (bytes), bytes };
    };
    const auto [x, xBytes] = makePiece ("<CLIP name=\"x\" text=\"" + juce::String::repeatedString ("x", 400) + "\"/>");
    const auto [z, zBytes] = makePiece ("<CLIP name=\"z\" text=\"" + juce::String::repeatedString ("z", 400) + "\"/>");

    {
        phazite::PieceStore store (folder, phazite::getThisComputer());
        REQUIRE (store.write ({ { x, xBytes } }));
        store.closeFiles();
    }

    const auto packA = folder.findChildFiles (juce::File::findFiles, false, "*.pack")[0];

    {
        // J written by the same computer apart (as a join did), then x's bytes in it damaged.
        const auto apart = temporary.folder.getChildFile ("apart");
        phazite::PieceStore store (apart, phazite::getThisComputer());
        phazite::setVersionsTimeForTests (juce::Time::currentTimeMillis() + 1000);
        REQUIRE (store.write ({ { x, xBytes }, { z, zBytes } }));
        phazite::setVersionsTimeForTests (0);
        store.closeFiles();
        const auto packJ = apart.findChildFiles (juce::File::findFiles, false, "*.pack")[0];
        juce::MemoryBlock j, a;
        REQUIRE (packJ.loadFileAsData (j));
        REQUIRE (packA.loadFileAsData (a));

        // x compressed, as A holds it between its mark and its index: found in J, a byte of it changed.
        const auto* aBytes = static_cast<const char*> (a.getData());
        const auto aIndexStart = (size_t) juce::ByteOrder::littleEndianInt64 (aBytes + a.getSize() - 28);
        auto* jBytes = static_cast<char*> (j.getData());
        const auto found = std::search (jBytes, jBytes + j.getSize(), aBytes + 4, aBytes + aIndexStart);
        REQUIRE (found != jBytes + j.getSize());
        found[(aIndexStart - 4) / 2] ^= 0x5a;
        REQUIRE (folder.getChildFile (packJ.getFileName()).replaceWithData (j.getData(), j.getSize()));
    }

    phazite::PieceStore::smallPackForTests = 16; // neither small: A is rewritten as a pack J holds the same pieces of

    {
        phazite::PieceStore store (folder, phazite::getThisComputer());
        REQUIRE (store.getNumOwnPacks() == 2);
        CHECK (store.joinPacks());
        store.closeFiles();
    }

    phazite::PieceStore::smallPackForTests = 0;
    const phazite::PieceStore store (folder, phazite::getThisComputer());
    CHECK (store.read (x).has_value());
    CHECK (store.read (z).has_value());
    store.closeFiles();
}

namespace
{
// What the store's writers of its small records must escape or carry as it is: both quotes, an ampersand, both angle brackets,
// a line's end (alone and after a carriage return), a tab, the delete character, and text past ASCII of two, three and four
// bytes.
const juce::String
    awkwardText (juce::CharPointer_UTF8 ("Say \"hi\" & 'bye' <now> >\nthen\ttab \r\nback \x7f del \xc3\xa9 \xe9\x9f\xb3 \xf0\x9d\x84\x9e"));

// A record's file as the store wrote it before its records were written without juce::ValueTree: the same record as a
// juce::ValueTree, its XML text in XmlElement's default format (toXmlString(), as the store's toText() took it from
// createXml()), written with "\n" for each line's end as the store writes a small file. Its bytes, kept here as the reference
// that pins the store's writer, whatever writes them.
void checkWrittenAsBefore (const juce::File& file, const juce::ValueTree& record)
{
    juce::MemoryOutputStream before;
    REQUIRE (before.writeText (record.toXmlString(), false, false, "\n"));
    juce::MemoryBlock written;
    REQUIRE (file.loadFileAsData (written));
    CHECK_MESSAGE (written == before.getMemoryBlock(), "written:\n"
                                                           << written.toString() << "\nas it was written before:\n"
                                                           << before.getMemoryBlock().toString());
}
} // namespace

TEST_CASE ("The store's records are written byte for byte as they were, whatever their values hold, and read back the same")
{
    namespace versions = schema::versions;
    TemporaryFolder temporary;
    const auto folder = getVersionsFolder (temporary);
    phazite::VersionStore store (folder, thisComputer);
    constexpr juce::int64 past32Bits = 1765432109876; // milliseconds since 1970, more than 32 bits hold

    SUBCASE ("A branch's record, and the song left on it (working.xml)")
    {
        phazite::BranchRecord branch;
        branch.id = "idea-2";
        branch.name = awkwardText;
        branch.colour = phazite::TrackColourKey::skyBlue;
        branch.head = "c0ffee";
        branch.computer = thisComputer;
        branch.changed = past32Bits;
        branch.deleted = true;
        branch.others.set ("laterField", awkwardText);
        branch.others.set ("laterEmpty", juce::String());
        branch.working = awkwardText;
        REQUIRE (store.writeBranch (branch));

        phazite::BranchRecord plain; // no head, not deleted, an empty name
        plain.id = "main";
        plain.colour = phazite::TrackColourKey::blue;
        plain.computer = thisComputer;
        REQUIRE (store.writeBranch (plain));

        juce::ValueTree expected (versions::BRANCH);
        expected.setProperty (versions::branchID, branch.id, nullptr);
        expected.setProperty (versions::branchName, branch.name, nullptr);
        expected.setProperty (versions::branchColour, juce::String ("skyBlue"), nullptr);
        expected.setProperty (versions::branchChanged, branch.changed, nullptr);
        expected.setProperty (versions::branchHead, branch.head, nullptr);
        expected.setProperty (versions::branchDeleted, true, nullptr);
        expected.setProperty ("laterField", awkwardText, nullptr);
        expected.setProperty ("laterEmpty", juce::String(), nullptr);

        const auto fileOf = [&folder] (const juce::String& id)
        {
            const auto files = folder.getChildFile ("branches").getChildFile (id).findChildFiles (juce::File::findFiles, false, "*.xml");
            REQUIRE (files.size() == 1);
            return files.getFirst();
        };

        checkWrittenAsBefore (fileOf ("idea-2"), expected);

        juce::ValueTree expectedPlain (versions::BRANCH);
        expectedPlain.setProperty (versions::branchID, plain.id, nullptr);
        expectedPlain.setProperty (versions::branchName, plain.name, nullptr);
        expectedPlain.setProperty (versions::branchColour, juce::String ("blue"), nullptr);
        expectedPlain.setProperty (versions::branchChanged, plain.changed, nullptr);
        checkWrittenAsBefore (fileOf ("main"), expectedPlain);

        juce::ValueTree working (versions::WORKING);
        working.appendChild (juce::ValueTree (versions::LEFT, { { versions::leftBranch, branch.id }, { versions::leftSong, awkwardText } }),
                             nullptr);
        checkWrittenAsBefore (store.getLocalFolder().getChildFile ("working.xml"), working);

        const auto read = store.readBranches();
        REQUIRE (read.size() == 2);
        const auto& again = read[0].id == branch.id ? read[0] : read[1];
        CHECK (again.id == branch.id);
        CHECK (again.name == branch.name);
        CHECK (again.colour == branch.colour);
        CHECK (again.head == branch.head);
        CHECK (again.changed == past32Bits);
        CHECK (again.deleted);
        CHECK (again.others == branch.others);
        CHECK (again.working == awkwardText);
        const auto& plainAgain = read[0].id == branch.id ? read[1] : read[0];
        CHECK (plainAgain.name.isEmpty());
        CHECK (plainAgain.head.isEmpty());
        CHECK_FALSE (plainAgain.deleted);
    }

    SUBCASE ("This computer's edited messages, written, and written again without one")
    {
        const std::map<juce::String, phazite::MessageEdit> edits { { "c1", { awkwardText, awkwardText, past32Bits } },
                                                                   { "c2", { {}, {}, 0 } } };

        for (const auto& [commit, edit] : edits)
            REQUIRE (store.writeMessage (commit, edit));

        const auto file = folder.getChildFile ("messages").findChildFiles (juce::File::findFiles, false, "*.xml");
        REQUIRE (file.size() == 1);

        const auto expectedOf = [] (const std::map<juce::String, phazite::MessageEdit>& held)
        {
            juce::ValueTree expected (versions::MESSAGES);

            for (const auto& [commit, edit] : held)
                expected.appendChild (juce::ValueTree (versions::MESSAGE, { { versions::messageCommit, commit },
                                                                            { versions::messageName, edit.name },
                                                                            { versions::messageNote, edit.note },
                                                                            { versions::messageChanged, edit.changed } }),
                                      nullptr);

            return expected;
        };

        checkWrittenAsBefore (file.getFirst(), expectedOf (edits));
        CHECK (store.readMessages() == edits);

        REQUIRE (store.forgetMessages ({ "c2" }));
        const std::map<juce::String, phazite::MessageEdit> left { { "c1", edits.at ("c1") } };
        checkWrittenAsBefore (file.getFirst(), expectedOf (left));
        CHECK (store.readMessages() == left);
    }

    SUBCASE ("A message holding a control character, which XML 1.0 has no way to hold")
    {
        const phazite::MessageEdit edit { juce::String ("bell") + juce::String::charToString (7) + "rung", "a", 1 };
        REQUIRE (store.writeMessage ("c1", edit));
        const auto file = folder.getChildFile ("messages").findChildFiles (juce::File::findFiles, false, "*.xml");
        REQUIRE (file.size() == 1);
        checkWrittenAsBefore (file.getFirst(),
                              juce::ValueTree (versions::MESSAGES, {},
                                               { juce::ValueTree (versions::MESSAGE, { { versions::messageCommit, "c1" },
                                                                                       { versions::messageName, edit.name },
                                                                                       { versions::messageNote, edit.note },
                                                                                       { versions::messageChanged, edit.changed } }) }));
        const auto read = store.readMessages();
        CHECK (read.count ("c1") == 1);
        CHECK (read == std::map<juce::String, phazite::MessageEdit> { { "c1", edit } });
    }

    SUBCASE ("The audio files' hashes (files.xml): those it knew, read back and written again with the one it read")
    {
        // What it knew: entries another run wrote (paths a song could hold, past 32 bits in size and time), as it wrote them.
        struct Known
        {
            juce::int64 size = 0, modified = 0;
            juce::String sha256;
        };

        std::map<juce::String, Known> known { { awkwardText, { past32Bits, past32Bits + 1, juce::String::repeatedString ("ab", 32) } },
                                              { "Sounds/" + awkwardText + ".wav", { 0, -1, juce::String::repeatedString ("0f", 32) } } };

        const auto expectedOf = [&known]
        {
            juce::ValueTree files (versions::FILES);

            for (const auto& [path, entry] : known)
                files.appendChild (juce::ValueTree (versions::FILE, { { versions::filePath, path },
                                                                      { versions::fileSize, entry.size },
                                                                      { versions::fileModified, entry.modified },
                                                                      { versions::fileHash, entry.sha256 } }),
                                   nullptr);

            return files;
        };

        const auto cache = store.getLocalFolder().getChildFile ("files.xml");
        REQUIRE (cache.getParentDirectory().createDirectory().wasOk());
        juce::MemoryOutputStream seeded;
        REQUIRE (seeded.writeText (expectedOf().toXmlString(), false, false, "\n"));
        REQUIRE (cache.replaceWithData (seeded.getData(), seeded.getDataSize()));

        // One read now: its entry joins those it knew, each of those read back from the file and written again.
        const juce::String path (juce::CharPointer_UTF8 ("Kick & 'Snare' \xc3\xa9.wav"));
        const auto sound = temporary.folder.getChildFile (path);
        const auto hashRead = [&known, &path, &sound, &store, &temporary]
        {
            const auto hashed = store.hashFiles ({ path }, temporary.folder);
            REQUIRE (hashed.size() == 1);
            juce::FileInputStream in (sound);
            REQUIRE (in.openedOk());
            known[path] = { sound.getSize(), sound.getLastModificationTime().toMilliseconds(), juce::SHA256 (in).toHexString() };
            CHECK (hashed[0].sha256 == known[path].sha256);
        };

        REQUIRE (sound.replaceWithText ("one"));
        hashRead();
        checkWrittenAsBefore (cache, expectedOf());

        // Changed: read again, and every entry written again from what the store read of its own file.
        REQUIRE (sound.replaceWithText ("two, longer"));
        hashRead();
        checkWrittenAsBefore (cache, expectedOf());
    }
}
