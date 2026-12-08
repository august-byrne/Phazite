// SPDX-License-Identifier: AGPL-3.0-or-later
// Merging three songs' states (model/versions/internal/SongMerge.h) against the merge of their trees it replaced
// (ReferenceMerge.h): every merge any test makes is compared already (MergeAlike.h, TestMain.cpp); these make the merges
// that reach the most of the rules. Random songs that went on from a parting each their own way, merged both ways, this
// line's song as it is and the parting's and the other line's as the store reads a version's song (cut into pieces and
// joined again: MergeAlike.h, readAsVersion()), with the trees written of the states; the representative song, with its plug-ins,
// edited on both lines; then the other line gone on again and merged a second time through the IDs the first merge gave anew
// (findTranslation(), translateIDs()), with the trees given; and the same line merged again, with nothing left to take.
// Each merged song is taken into this line's song as Merge takes it, one step whose Undo and Redo are exact (UndoCheck.h),
// and holds together as it opens (SongCheck.h). Every clash is chosen each way (0 what was before both, 1 this line's, 2
// the other line's), each choice on a fresh copy of the merged song, and of the tree form's merged song, through the same
// areas' choosers in the order Merge asks them (VersionsModel.cpp: chooseInAreas()): each the same area, the same answer
// and the same song after. Each merge starts from songs of its own. What the random lines' merges make is pinned as golden
// numbers too (tests/golden/versions/merges.json), recorded while the comparison passed: the proof that outlasts the tree form.
#include "GoldenFiles.h"
#include "MergeAlike.h"
#include "RandomEdits.h"
#include "ReferenceDiff.h"
#include "ReferenceMerge.h"
#include "RepresentativeSong.h"
#include "SandboxedPlugins.h"
#include "SongCheck.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestPlugin.h"
#include "TreeForm.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/ElementTree.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/Devices.h"
#include "model/devices/internal/Parameters.h"
#include "model/midi/internal/MidiLinks.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/internal/Modulation.h"
#include "model/notes/internal/Notes.h"
#include "model/plugins/internal/DeviceStore.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/versions/internal/ApplySong.h"
#include "model/versions/internal/AreaClashes.h"
#include "model/versions/internal/SongDiff.h"
#include "model/versions/internal/SongMerge.h"
#include "model/versions/internal/SongPieces.h"

#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

// The random songs' rounds and seeds, and the representative song's rounds. Measured in the windows-debug build on 2026-12-07,
// the file's three cases together: 31 to 44 s (the random lines 22 s, the representative song 8 to 19 s, with its plug-ins'
// helpers), 52 merges compared and 804 choices made each way; a file's limit under the sanitizers on CI is 600 s.
constexpr int randomRounds = 10;
constexpr juce::int64 firstSeed = 20261207;
constexpr int partingEdits = 30;
constexpr int sideEdits = 12;
constexpr int representativeRounds = 3;
constexpr juce::int64 firstRepresentativeSeed = 20261307;

namespace
{
using namespace phazite::test;

// A clash's kind, as the merges here count them: the element its path ends at, with "=" and the property for a property's,
// alone for a whole element's.
std::string getClashKind (const phazite::MergeClash& clash)
{
    const auto last = clash.path.isEmpty() ? juce::String ("PHAZITE") : clash.path[clash.path.size() - 1];
    const auto type = last.upToFirstOccurrenceOf (":", false, false);
    return (type + (clash.property.isNull() ? juce::String() : "=" + clash.property.toString())).toStdString();
}

juce::String writeText (const phazite::SongState& state)
{
    juce::MemoryOutputStream out;
    phazite::writeProjectText (out, state);
    return out.toString();
}

// A clash chosen each way (0 what was before both, 1 this line's, 2 the other line's): how the chooser that took it answered
// (its area, " (refused)" where it refused), and the song after.
struct ChosenEachWay
{
    std::array<juce::String, 3> answers;
    std::array<SongFingerprint, 3> songs;
};

// What the merges here reached, counted: the clashes by the element their path ends at (with "=" and the property for a
// property's, alone for a whole element's), the notes by what they say, each area's chooser by how it answered, the IDs
// given anew, and the merges of each kind.
struct Reached
{
    std::map<std::string, int> clashes, notes, choosers, shapes;
    int idsGivenAnew = 0, merges = 0, choices = 0, secondMerges = 0, mergesAgain = 0;

    // What the merges made, pinned as golden numbers (tests/golden/versions/merges.json), recorded while each merge is compared
    // with the tree form's: for each merge in order, its merged song (takeSongFingerprint(): GoldenFiles.h), its next ID, its
    // clashes by kind, its notes and the IDs it gave anew; then, for each clash, its kind and each choice's answer and song. The
    // sounds' folder is the one the songs' audio clips read, written as $PROJECT.
    juce::StringArray pinned;
    juce::File soundsFolder;

    void pin (const phazite::MergeResult& merged, const std::vector<ChosenEachWay>& chosen)
    {
        const auto quoted = [] (const juce::String& text) { return juce::JSON::toString (text); };
        const auto song = takeSongFingerprint (merged.song, soundsFolder);
        std::map<std::string, int> kinds;

        for (const auto& clash : merged.clashes)
            ++kinds[getClashKind (clash)];

        // A list's items, each on a line of its own, or none.
        const auto listed = [] (const juce::StringArray& items)
        { return items.isEmpty() ? juce::String ("[]") : "[\n        " + items.joinIntoString (",\n        ") + "\n      ]"; };

        juce::StringArray lines, items;
        lines.add ("    {");
        lines.add ("      \"merge\": " + juce::String (pinned.size() + 1) + ",");
        lines.add ("      \"song\": { \"sha256\": " + quoted (song.sha256) + ", \"length\": " + juce::String ((juce::uint64) song.length)
                   + ", \"nextID\": " + juce::String ((juce::uint64) merged.song.nextID) + " },");

        for (const auto& [kind, count] : kinds)
            items.add (quoted (kind) + ": " + juce::String (count));

        lines.add ("      \"clashes\": { " + items.joinIntoString (", ") + " },");
        items.clear();

        for (const auto& note : merged.notes)
            items.add (quoted (note));

        lines.add ("      \"notes\": " + listed (items) + ",");
        items.clear();

        for (const auto& id : merged.renumbered)
            items.add (quoted (id.clip + ": " + juce::String ((juce::uint64) id.from) + " -> " + juce::String ((juce::uint64) id.to)));

        lines.add ("      \"renumbered\": " + listed (items) + ",");
        items.clear();

        for (size_t i = 0; i < chosen.size(); ++i)
        {
            const auto& each = chosen[i];
            items.add ("{ \"clash\": " + quoted (getClashKind (merged.clashes[i])) + ", \"by\": [ " + quoted (each.answers[0]) + ", "
                       + quoted (each.answers[1]) + ", " + quoted (each.answers[2]) + " ], \"songs\": [ " + quoted (each.songs[0].sha256)
                       + ", " + quoted (each.songs[1].sha256) + ", " + quoted (each.songs[2].sha256) + " ] }");
        }

        lines.add ("      \"chosen\": " + listed (items));
        lines.add ("    }");
        pinned.add (lines.joinIntoString ("\n"));
    }

    // The golden file's text: what it is, then the merges.
    juce::String writePinned() const
    {
        return "{\n  \"about\": \"The merges of MergeAlikeTests.cpp's random lines as golden numbers: each merged song's normalised "
               "text by the first 16 digits of its SHA-256 and its length, its next ID, its clashes by kind, its notes, the IDs it "
               "gave anew, and for each clash its kind, how its chooser answered each of the three choices and the song after "
               "each. Regenerate with PHAZITE_UPDATE_GOLDEN=1 (CLAUDE.md).\",\n"
               "  \"merges\": [\n"
               + pinned.joinIntoString (",\n") + "\n  ]\n}\n";
    }

    // What the three songs a merge was given hold, by the shape of what the lines did (shapes): a clip moved onto another track
    // on one side, or on both to different tracks; a folder taken away on one side; an alias group whose notes both sides
    // changed; and a container changed on one side, or on both.
    void countShapes (const juce::ValueTree& base, const juce::ValueTree& ours, const juce::ValueTree& theirs)
    {
        // Each clip's track, each folder, each alias group's first clip's notes and each container, by its ID.
        struct Held
        {
            std::map<std::uint64_t, std::uint64_t> clipTracks;
            std::set<std::uint64_t> folders;
            std::map<std::uint64_t, juce::ValueTree> groups, containers;
        };

        const auto collect = [] (const juce::ValueTree& song)
        {
            Held held;
            const std::function<void (const juce::ValueTree&, std::uint64_t)> visit =
                [&held, &visit] (const juce::ValueTree& element, std::uint64_t track)
            {
                for (const auto& child : element)
                {
                    auto in = track;

                    if (child.hasType (phazite::schema::TRACK))
                    {
                        in = phazite::readID (child[phazite::schema::trackID]);

                        if (child[phazite::schema::trackKind].toString() == phazite::schema::trackIsFolder)
                            held.folders.insert (in);
                    }
                    else if (child.hasType (phazite::schema::CLIP))
                    {
                        held.clipTracks[phazite::readID (child[phazite::schema::clipID])] = track;

                        if (child.hasProperty (phazite::schema::clipLink))
                            held.groups.emplace (phazite::readID (child[phazite::schema::clipLink]), child);
                    }
                    else if (child.hasType (phazite::schema::CONTAINER))
                    {
                        held.containers[phazite::readID (child[phazite::schema::deviceID])] = child;
                    }

                    visit (child, in);
                }
            };

            visit (song, 0);
            return held;
        };

        const auto b = collect (base), o = collect (ours), t = collect (theirs);

        for (const auto& [clip, track] : b.clipTracks)
        {
            const auto here = o.clipTracks.find (clip), there = t.clipTracks.find (clip);

            if (here == o.clipTracks.end() || there == t.clipTracks.end())
                continue;

            const auto movedHere = here->second != track, movedThere = there->second != track;

            if (movedHere && movedThere && here->second != there->second)
                ++shapes["a clip moved on both sides"];
            else if (movedHere != movedThere)
                ++shapes["a clip moved on one side"];
        }

        for (const auto folder : b.folders)
            if ((o.folders.count (folder) == 0) != (t.folders.count (folder) == 0))
                ++shapes["a folder taken away on one side"];

        const auto notesOf = [] (const juce::ValueTree& clip)
        {
            juce::ValueTree copied ("NOTES");

            for (const auto& child : clip)
                if (child.hasType (phazite::schema::NOTE))
                    copied.appendChild (child.createCopy(), nullptr);

            return copied;
        };

        for (const auto& [group, clip] : b.groups)
        {
            const auto here = o.groups.find (group), there = t.groups.find (group);

            if (here != o.groups.end() && there != t.groups.end() && ! notesOf (here->second).isEquivalentTo (notesOf (clip))
                && ! notesOf (there->second).isEquivalentTo (notesOf (clip)))
                ++shapes["an alias group's notes changed on both sides"];
        }

        for (const auto& [id, container] : b.containers)
        {
            const auto here = o.containers.find (id), there = t.containers.find (id);

            if (here == o.containers.end() || there == t.containers.end())
                continue;

            const auto changedHere = ! here->second.isEquivalentTo (container), changedThere = ! there->second.isEquivalentTo (container);

            if (changedHere && changedThere)
                ++shapes["a container changed on both sides"];
            else if (changedHere != changedThere)
                ++shapes["a container changed on one side"];
        }
    }

    void count (const phazite::MergeResult& merged)
    {
        ++merges;
        idsGivenAnew += (int) merged.renumbered.size();

        for (const auto& clash : merged.clashes)
            ++clashes[getClashKind (clash)];

        static const std::array<const char*, 7> kinds { "taken away here and moved there",   "moved on both sides",
                                                        "changed here and taken away there", "taken away here and changed there",
                                                        "moved here and taken away there",   "changed on both sides",
                                                        "both sides changed its clips" };

        for (const auto& note : merged.notes)
        {
            const auto* kind = "other";

            for (const auto* each : kinds)
                if (note.contains (each))
                    kind = each;

            ++notes[kind];
        }
    }

    static int countAll (const std::map<std::string, int>& counts)
    {
        auto all = 0;

        for (const auto& [name, count] : counts)
            all += count;

        return all;
    }

    void report() const
    {
        juce::StringArray lines;
        lines.add ("merges " + juce::String (merges) + ", second merges " + juce::String (secondMerges) + ", merged again "
                   + juce::String (mergesAgain) + ", IDs given anew " + juce::String (idsGivenAnew) + ", choices "
                   + juce::String (choices));

        for (const auto& [name, count] : clashes)
            lines.add ("clash " + juce::String (name) + ": " + juce::String (count));

        for (const auto& [name, count] : notes)
            lines.add ("note " + juce::String (name) + ": " + juce::String (count));

        for (const auto& [name, count] : choosers)
            lines.add ("chooser " + juce::String (name) + ": " + juce::String (count));

        for (const auto& [name, count] : shapes)
            lines.add ("shape " + juce::String (name) + ": " + juce::String (count));

        MESSAGE (lines.joinIntoString ("\n"));
    }
};

// A state as a version's file holds it: cut into its pieces, joined again as the store joins a commit's song, and read.
phazite::SongState asVersion (const phazite::SongState& state)
{
    return phazite::readSongTree (readAsVersion (state));
}

// The areas' choosers in the order Merge asks them (VersionsModel.cpp: chooseInAreas()), each with its name.
using Chooser = phazite::AreaChoice (*) (phazite::Song&, const phazite::MergeClash&, int, const phazite::MergeSides&);

const std::vector<std::pair<const char*, Chooser>>& getChoosers()
{
    static const std::vector<std::pair<const char*, Chooser>> choosers {
        { "song's own", &phazite::chooseSongOwnClash },
        { "tempo map", &phazite::chooseTempoMapClash },
        { "chord lane", &phazite::chooseChordLaneClash },
        { "MIDI link", &phazite::chooseMidiLinkClash },
        { "section", &phazite::chooseSectionClash },
        { "modulation", &phazite::chooseModulationClash },
        { "send", &phazite::chooseSendClash },
        { "device store", &phazite::chooseDeviceStoreClash },
        { "device", &phazite::chooseDeviceClash },
        { "curve", &phazite::chooseCurveClash },
        { "note", &phazite::chooseNoteClash },
        { "clip", &phazite::chooseClipClash },
        { "track", &phazite::chooseTrackClash },
    };

    return choosers;
}

// A clash chosen in a song as Merge chooses it, in a step of its own: which chooser took it and how it answered.
struct Chosen
{
    juce::String area = "none";
    phazite::AreaChoice choice = phazite::AreaChoice::notTheArea;
};

Chosen choose (phazite::Song& song, const phazite::MergeClash& clash, int value, const phazite::MergeSides& sides)
{
    const phazite::UndoStep step (song, "Choose");

    for (const auto& [name, chooser] : getChoosers())
    {
        if (const auto choice = chooser (song, clash, value, sides); choice != phazite::AreaChoice::notTheArea)
        {
            if (choice == phazite::AreaChoice::chosen)
                phazite::removeBrokenReferences (song);

            return { name, choice };
        }
    }

    return {};
}

// A merged song taken into a copy of this line's song as Merge takes it: one step, what names what is gone taken away.
phazite::Song::Ptr takeIn (const phazite::SongState& ours, const phazite::SongState& merged)
{
    auto song = phazite::makeSong (ours);
    const phazite::UndoStep step (*song, "Merge");
    phazite::makeSongLike (*song, merged);
    phazite::removeBrokenReferences (*song);
    return song;
}

// A merge made by the model (compared with the tree form as every merge is), then taken in, its Undo and Redo exact and the
// song it makes holding together; and every clash chosen each way on fresh copies of the merged song and of the tree form's,
// alike. The songs merged are this line's as it is and the others as versions' files hold them; with their trees, where
// given (a second merge's, translated), else made of them. What it merged, for a merge after it.
phazite::MergeResult mergeAndChoose (Reached& reached, const phazite::SongState& base, const phazite::SongState& ours,
                                     const phazite::SongState& theirs, const phazite::MergeWritten* given = nullptr)
{
    const auto comparedBefore = countMergesCompared();
    auto next = std::max ({ base.nextID, ours.nextID, theirs.nextID, (std::uint64_t) 1 });
    const auto makeID = [&next] { return next++; };
    const auto lines = phazite::findChanges (base, theirs);
    auto merged = phazite::mergeSongs (std::optional (base), ours, theirs, lines, makeID, given);
    CHECK (countMergesCompared() == comparedBefore + 1);
    reached.count (merged);

    // Taken in, one step whose Undo and Redo are exact, holding together as it opens.
    {
        auto song = phazite::makeSong (ours);
        UndoCheck undo (*song);
        undo.checkSeveral ("Merge",
                           [&]
                           {
                               const phazite::UndoStep step (*song, "Merge");
                               phazite::makeSongLike (*song, merged.song);
                               phazite::removeBrokenReferences (*song);
                           });
        checkSong (*copyAsOpened (*song));
    }

    // The tree form's merge of the same trees, given the same IDs, for the songs its clashes are chosen in.
    struct
    {
        juce::ValueTree base, ours, theirs;
    } trees;

    if (given != nullptr)
        trees = { toValueTree (given->base), toValueTree (given->ours), toValueTree (given->theirs) };
    else
        trees = { writeAsReference (base), writeAsReference (ours), writeAsReference (theirs) };

    reached.countShapes (trees.base, trees.ours, trees.theirs);
    auto replayed = std::max ({ base.nextID, ours.nextID, theirs.nextID, (std::uint64_t) 1 });
    const auto expected = phazite::reference::mergeSongs (trees.base, trees.ours, trees.theirs, lines, [&replayed] { return replayed++; });
    REQUIRE (expected.clashes.size() == merged.clashes.size());

    const auto values = takeIn (ours, merged.song);
    const auto treeForm = takeIn (ours, phazite::readSongTreeInPart (expected.song).state);
    REQUIRE (writeText (phazite::getSongState (*values)) == writeText (phazite::getSongState (*treeForm)));
    const auto mergedState = phazite::getSongState (*values);
    const auto sides = sidesOf (trees.base, trees.ours, trees.theirs);
    std::vector<ChosenEachWay> chosenSongs (merged.clashes.size());

    for (size_t i = 0; i < merged.clashes.size(); ++i)
    {
        for (int value = 0; value < 3; ++value)
        {
            INFO ("clash " << i << " (" << merged.clashes[i].path.joinIntoString (" ").toStdString() << " "
                           << merged.clashes[i].property.toString().toStdString() << "), chosen " << value);
            const auto one = phazite::makeSong (mergedState);
            const auto other = phazite::makeSong (phazite::getSongState (*treeForm));
            const auto chosen = choose (*one, merged.clashes[i], value, sides);
            const auto chosenInTreeForm = choose (*other, expected.clashes[i], value, sides);
            ++reached.choices;
            ++reached.choosers[(chosen.area + (chosen.choice == phazite::AreaChoice::refused ? " (refused)" : "")).toStdString()];
            CHECK (chosen.area == chosenInTreeForm.area);
            CHECK (chosen.choice == chosenInTreeForm.choice);
            CHECK (chosen.choice != phazite::AreaChoice::notTheArea);
            chosenSongs[i].answers[(size_t) value] = chosen.area + (chosen.choice == phazite::AreaChoice::refused ? " (refused)" : "");
            chosenSongs[i].songs[(size_t) value] = takeSongFingerprint (phazite::getSongState (*one), reached.soundsFolder);
            const auto differences = findStateDifferences (phazite::getSongState (*other), phazite::getSongState (*one));

            if (! differences.empty())
                CHECK (describeSongDifferences (writeText (phazite::getSongState (*other)), writeText (phazite::getSongState (*one)))
                           .joinIntoString ("\n")
                           .toStdString()
                       == "");
        }
    }

    reached.pin (merged, chosenSongs);
    return merged;
}

// Clips moved, a folder taken away, an alias group's notes and a container changed, by a line (side 0 or 1) as two lines
// that went on from one song do, each where the song still holds what it needs, of what the parting held (IDs below its
// count: what each line added since has the same IDs on both, as two computers count): each line moves a clip of its own onto
// another track (side 0 the parting's first clip, side 1 its second), and both move its last one, each onto another track;
// the line of side 1 takes the first folder away (its tracks stay); each changes the notes of the first alias group that holds
// notes, through a clip of its own in it (side 0 its first, side 1 its last); each sets the length of the parting's third
// clip, links one MIDI controller to the volume of a track of its own and renames the first container's first macro, each its
// own way; and each sets a value by hand of the first device in the first container, each to its own value. In the caller's
// step.
void editShapes (phazite::Song& song, int side, std::uint64_t partingCount)
{
    const auto fromParting = [partingCount] (auto id) { return id.getRaw() < partingCount; };
    std::vector<phazite::TrackID> holders;

    for (const auto track : phazite::getTrackIDs (song))
        if (fromParting (track) && ! phazite::isFolder (song, track) && ! phazite::isReturnTrack (song, track))
            holders.push_back (track);

    std::vector<phazite::ClipID> clips;

    for (const auto clip : phazite::getAllClips (song))
        if (fromParting (clip))
            clips.push_back (clip);

    std::sort (clips.begin(), clips.end(), [] (auto a, auto b) { return a.getRaw() < b.getRaw(); });

    // Onto a track it isn't on that can hold it: the choice'th of those after its own, in the song's order.
    const auto moveOn = [&song, &holders] (phazite::ClipID clip, size_t choice)
    {
        const auto from = phazite::getClipTrack (song, clip);
        const auto at = std::find (holders.begin(), holders.end(), from);

        if (at == holders.end())
            return;

        std::vector<phazite::TrackID> can;

        for (size_t i = 1; i < holders.size(); ++i)
            if (const auto to = holders[((size_t) (at - holders.begin()) + i) % holders.size()];
                phazite::canTrackHold (song, to, phazite::isMidiClip (song, clip), { clip }))
                can.push_back (to);

        if (choice < can.size())
            phazite::moveClip (song, clip, phazite::getClipRange (song, clip).getStart(), can[choice]);
    };

    if (clips.size() > 2)
    {
        moveOn (clips[(size_t) side], 0);
        moveOn (clips.back(), (size_t) side);
    }

    if (side == 1)
    {
        for (const auto track : phazite::getTrackIDs (song))
        {
            if (phazite::isFolder (song, track))
            {
                phazite::ungroupFolder (song, track);
                break;
            }
        }
    }

    for (const auto clip : clips)
    {
        const auto group = phazite::getAliasClips (song, clip);

        if (group.size() < 2 || phazite::getClipNotes (song, clip).empty())
            continue;

        const auto through = side == 0 ? group.front() : group.back();

        if (const auto notes = phazite::getClipNotes (song, through); ! notes.empty())
            phazite::setNoteVelocities (song, { phazite::NoteRef { through, notes.back().id } }, side == 0 ? 20 : 110);

        break;
    }

    // And the same things each its own way, which the random edits reach on both lines only now and then: a clip's length
    // (the parting's third), a MIDI controller linked to a track's volume (each line another track's), and a container's
    // first macro's name.
    if (clips.size() > 3)
        phazite::trimClipEnd (song, clips[2], phazite::getClipRange (song, clips[2]).getStart() + lasting (side == 0 ? 3.0 : 5.0));

    if (holders.size() > 1)
        phazite::linkMidiController (
            song, { 1, 30 },
            { phazite::getFader (song, holders[(size_t) side]), phazite::getVolumeParameterID (song, holders[(size_t) side]) });

    for (const auto track : phazite::getTrackIDs (song))
    {
        for (const auto device : phazite::getDevices (song, track))
        {
            if (! phazite::isContainer (song, device))
                continue;

            if (const auto macros = phazite::getContainerMacros (song, device); ! macros.empty())
                phazite::renameMacro (song, macros.front(), side == 0 ? "Ours" : "Theirs");

            for (const auto inside : phazite::getContainerDevices (song, device))
            {
                const auto type = copyDevice (song, inside)[phazite::schema::deviceType].toString().toStdString();

                if (const auto* info = phazite::findOwnDevice (type); info != nullptr && ! info->parameters.empty())
                {
                    const auto& parameter = info->parameters.back();
                    const auto along = side == 0 ? 0.25f : 0.75f;
                    const auto value =
                        phazite::devices::constrain (parameter, parameter.minimum + along * (parameter.maximum - parameter.minimum));
                    phazite::setValueSetByHand (song, { inside, juce::String (parameter.id.data(), parameter.id.size()) }, value);
                    break;
                }
            }

            return;
        }
    }
}

// What a parting holds for editShapes() to find: a folder with a track in it, and an alias of the first MIDI clip that holds
// notes, after it on its track. In the caller's step.
void addShapes (phazite::Song& song)
{
    const auto inFolder = phazite::addTrackAtEnd (song, false, nullptr);
    phazite::groupIntoFolder (song, { inFolder }, nullptr);

    for (const auto clip : phazite::getAllClips (song))
    {
        if (! phazite::isMidiClip (song, clip) || phazite::getClipNotes (song, clip).empty())
            continue;

        if (const auto copies = phazite::copyClips (song, { clip }, true); ! copies.empty())
            phazite::moveClip (song, copies.front(), phazite::getClipRange (song, clip).getEnd(), phazite::getClipTrack (song, clip));

        break;
    }
}

// A line gone on from a song: random edits, then an edit of each area alone (RandomEdits.h: editOneArea()), each its own
// step, so that two lines gone on from one song change the same things often (a send's level, a macro, a value set by hand,
// a curve, a section's name, a tempo, a chord, a MIDI link, the project's notes, a track's name) and their merges clash; and
// clips moved, a folder taken away, an alias group's notes and a container changed by each line its way (editShapes()). No
// edit sets a track's output, and each send goes to a return made with it: no merge here can close a loop (RandomEdits.cpp).
phazite::Song::Ptr goOnFrom (const phazite::SongState& state, juce::int64 seed, const juce::File& sounds, int edits, int side)
{
    auto next = phazite::makeSong (state);
    RandomEdits random (*next, seed, sounds);
    random.edit (edits);

    for (int kind = 0; kind < RandomEdits::numOneAreaKinds; ++kind)
    {
        const phazite::UndoStep step (*next, "One Area");
        random.editOneArea (kind);
    }

    // And the same things on every line, each its own way: the first track's volume, and the velocity of the first note of
    // the first clip that holds notes, and a device's value set by hand (a clash on a track's property, on a note's and in the
    // devices' store, each line's value its own).
    {
        const phazite::UndoStep step (*next, "The Same Things");

        if (const auto tracks = phazite::getTrackIDs (*next); ! tracks.empty())
            phazite::setChannelVolume (*next, tracks.front(), -random.random.nextFloat() * 24.0f);

        for (const auto clip : phazite::getAllClips (*next))
        {
            if (const auto notes = phazite::getClipNotes (*next, clip); ! notes.empty())
            {
                phazite::setNoteVelocities (*next, { phazite::NoteRef { clip, notes.front().id } }, 1 + random.random.nextInt (127));
                break;
            }
        }

        // And the first parameter of the first device of Phazite's own on a track, set by hand (what the store holds).
        const auto setFirstValue = [&next, &random]
        {
            for (const auto track : phazite::getTrackIDs (*next))
            {
                for (const auto device : phazite::getDevices (*next, track))
                {
                    const auto type = copyDevice (*next, device)[phazite::schema::deviceType].toString().toStdString();

                    if (const auto* info = phazite::findOwnDevice (type); info != nullptr && ! info->parameters.empty())
                    {
                        const auto& parameter = info->parameters.front();
                        const auto along = random.random.nextFloat();
                        const auto value =
                            phazite::devices::constrain (parameter, parameter.minimum + along * (parameter.maximum - parameter.minimum));
                        phazite::setValueSetByHand (*next, { device, juce::String (parameter.id.data(), parameter.id.size()) }, value);
                        return;
                    }
                }
            }
        };

        setFirstValue();
    }

    {
        const phazite::UndoStep step (*next, "Shapes");
        editShapes (*next, side, state.nextID);
    }

    return next;
}

// Two lines that parted from a song, each gone on its own way, merged both ways; then the other line gone on again and
// merged a second time into what the first merge made, through the IDs it gave anew; then the same line merged again, with
// nothing left to take.
void mergeLines (Reached& reached, const phazite::SongState& parting, juce::int64 seed, const juce::File& sounds)
{
    const auto partingAsVersion = asVersion (parting);
    const auto one = goOnFrom (parting, seed, sounds, sideEdits, 0);
    const auto two = goOnFrom (parting, seed + 1, sounds, sideEdits, 1);
    const auto stateOfOne = phazite::getSongState (*one), stateOfTwo = phazite::getSongState (*two);

    // Each way: this line's song as it is, the other's as its version holds it.
    const auto first = mergeAndChoose (reached, partingAsVersion, stateOfOne, asVersion (stateOfTwo));
    mergeAndChoose (reached, partingAsVersion, stateOfTwo, asVersion (stateOfOne));

    // The merged song, as Merge leaves this line's; the other line gone on from where it was merged.
    const auto merged = takeIn (stateOfOne, first.song);
    const auto ours = phazite::getSongState (*merged);
    const auto twoAgain = goOnFrom (stateOfTwo, seed + 2, sounds, sideEdits / 2, 1);

    // Merged again: the parting now the other line's song as the first merge took it, both numbered as this line's through
    // what the first merge gave anew, as the versions' model numbers them (VersionsModel.cpp: workOutMerge()).
    {
        ++reached.secondMerges;
        auto base = readAsVersion (stateOfTwo);
        auto theirs = readAsVersion (phazite::getSongState (*twoAgain));
        auto next = std::max ({ ours.nextID, phazite::findNextID (base), phazite::findNextID (theirs) });
        const auto translation = phazite::findTranslation (base, theirs, first.renumbered, [&next] { return next++; });
        phazite::translateIDs (base, translation.all);
        phazite::translateIDs (theirs, translation.all);
        const phazite::MergeWritten trees { toElementTree (base), phazite::writeElementTree (ours), toElementTree (theirs) };
        const auto given = countMergesGivenTrees();
        mergeAndChoose (reached, phazite::readSongTree (base), ours, phazite::readSongTree (theirs), &trees);
        CHECK (countMergesGivenTrees() > given);
    }

    // And the line merged first merged again into what it made: nothing left to take, no clash, no note, the song as it is.
    {
        ++reached.mergesAgain;
        const auto twoAsVersion = asVersion (stateOfTwo);
        const auto again = mergeAndChoose (reached, twoAsVersion, ours, twoAsVersion);
        CHECK (again.clashes.empty());
        CHECK (again.notes.isEmpty());
        CHECK (again.renumbered.empty());
        CHECK (writeText (phazite::getSongState (*takeIn (ours, again.song))) == writeText (ours));
    }
}

// The representative song, open in a project of its own, its plug-ins the tests' stand-ins.
struct RepresentativeProject
{
    RepresentativeProject()
    {
        juce::String error;
        project = phazite::Project::create (temp.folder, "Representative", error);
        INFO (error.toStdString());
        REQUIRE (project != nullptr);
        setSong (context, &project->getSong());
        addRepresentativeSong (*project, context, temp.folder.getChildFile ("Sounds"));
        dispatchPendingMessages();
    }

    ~RepresentativeProject() { setSong (context, nullptr); }

    const TestPlugin testPlugin;
    const SandboxedPlugins sandboxedPlugins;
    TemporaryFolder temp;
    std::unique_ptr<phazite::Project> project;
    phazite::ProjectContext context { getEngineContext() };
};
} // namespace

// In the golden suite too: what these merges make is pinned as golden numbers (Reached::pin()).
TEST_CASE ("Merged as states: random lines that parted are merged both ways, again and once more as the tree form merges them, "
           "and each clash is chosen each way alike"
           * doctest::test_suite ("golden"))
{
    TemporaryFolder sounds;
    const auto comparedBefore = countMergesCompared();
    const auto differingBefore = countMergesDiffering();
    const auto madeBefore = countMergesWithTreesMade();
    Reached reached;
    reached.soundsFolder = sounds.folder;
    const FingerprintTexts texts; // what a pin that doesn't match shows

    for (int round = 0; round < randomRounds; ++round)
    {
        const auto seed = firstSeed + 10 * round;
        INFO ("seed " << seed);
        auto parting = phazite::createSong();
        RandomEdits random (*parting, seed, sounds.folder);
        random.edit (partingEdits);

        {
            const phazite::UndoStep step (*parting, "One of Each");
            random.addOneOfEach(); // something of each kind for both lines to change
            addShapes (*parting);  // and a folder and an alias group, for what the lines move, take away and change
        }

        mergeLines (reached, phazite::getSongState (*parting), seed + 1, sounds.folder);
    }

    reached.report();
    CHECK (countMergesDiffering() == differingBefore);
    CHECK (countMergesCompared() - comparedBefore == (std::uint64_t) reached.merges);
    CHECK (countMergesWithTreesMade() - madeBefore == (std::uint64_t) (reached.merges - reached.secondMerges));
    CHECK (reached.merges == 4 * randomRounds);
    CHECK (reached.idsGivenAnew > 0);
    CHECK (reached.choices > 0);
    CHECK (reached.choices == 3 * reached.countAll (reached.clashes));

    // What these seeds reach, each at least once (their counts are printed above): the clashes of every kind the edits make
    // on both lines, the notes of what one line changed and the other took away, and every area's chooser but the devices'
    // store's, whose values set by hand on both lines land on different devices.
    for (const auto* kind : { "CHORDLANE", "CURVE", "LASTKEY", "MIDILINK", "NOTE=velocity", "PHAZITE=notes", "SECTION=name", "SEND=level",
                              "TEMPO=bpm", "TRACK=name", "TRACK=volume", "CLIP=length", "MACRO=name" })
        CHECK_MESSAGE (reached.clashes.count (kind) > 0, std::string (kind));

    for (const auto* kind : { "changed here and taken away there", "taken away here and changed there", "both sides changed its clips" })
        CHECK_MESSAGE (reached.notes.count (kind) > 0, std::string (kind));

    for (const auto* area : { "song's own", "tempo map", "chord lane", "MIDI link", "section", "modulation", "send", "device", "curve",
                              "note", "clip", "track", "modulation (refused)", "note (refused)" })
        CHECK_MESSAGE (reached.choosers.count (area) > 0, std::string (area));

    // And what the lines' shapes give the merge (editShapes()): clips moved on one side and on both, a folder taken away, an
    // alias group's notes changed on both sides, and containers changed; with the note a move on both sides makes.
    for (const auto* shape :
         { "a clip moved on one side", "a clip moved on both sides", "a folder taken away on one side",
           "an alias group's notes changed on both sides", "a container changed on one side", "a container changed on both sides" })
        CHECK_MESSAGE (reached.shapes.count (shape) > 0, std::string (shape));

    CHECK (reached.notes.count ("moved on both sides") > 0);

    // And what they made, as the golden numbers pinned it.
    checkGoldenText (
        "versions/merges.json", reached.writePinned(),
        [] (const juce::String& expected, const juce::String& actual) { return compareLines (expected, actual, 40); }, texts);
}

TEST_CASE ("Merged as states: a plug-in's program and value set by hand changed on both lines clash in the devices' store, and "
           "each is chosen each way as the tree form's")
{
    // What the devices' store holds of a plug-in (DeviceStore.h), which no random edit changes on both lines alike: its program
    // and a value set by hand, each line its own. Nothing loads it: the song is the store's values alone.
    auto parting = phazite::createSong();
    const auto track = phazite::ensureTracks (*parting, 1).front();
    phazite::DeviceID plugin;

    {
        const phazite::UndoStep step (*parting, "Plug-in");
        plugin = addPluginDevice (*parting, track, TestPlugin::getDescription());
        phazite::setPluginProgramInStep (*parting, plugin, 1);
        phazite::setPluginValueSetByHand (*parting, plugin, TestPlugin::gainID, 0.5f, 1.0f);
    }

    const auto lineOf = [&parting, plugin] (int program, float gain)
    {
        auto line = phazite::makeSong (phazite::getSongState (*parting));
        const phazite::UndoStep step (*line, "Line");
        phazite::setPluginProgramInStep (*line, plugin, program);
        phazite::setPluginValueSetByHand (*line, plugin, TestPlugin::gainID, gain, 0.5f);
        return line;
    };

    const auto ours = lineOf (2, 0.25f), theirs = lineOf (3, 0.75f);
    const auto differingBefore = countMergesDiffering();
    Reached reached;
    const auto merged = mergeAndChoose (reached, phazite::getSongState (*parting), phazite::getSongState (*ours),
                                        asVersion (phazite::getSongState (*theirs)));
    reached.report();
    CHECK (countMergesDiffering() == differingBefore);

    // Two clashes, each chosen three ways, by the store's chooser.
    REQUIRE (merged.clashes.size() == 2);
    CHECK (reached.choosers["device store"] == 6);
    CHECK (reached.clashes["DEVICE=" + phazite::schema::pluginProgram.getName().toString().toStdString()] == 1);
    CHECK (reached.clashes["VALUE=" + phazite::schema::valueSetByHand.getName().toString().toStdString()] == 1);
}

TEST_CASE ("Merged as states: the representative song, with its plug-ins, edited on two lines, merges as the tree form merges it")
{
    RepresentativeProject r;
    const auto representative = phazite::getSongState (r.project->getSong());
    const auto differingBefore = countMergesDiffering();
    Reached reached;

    for (int round = 0; round < representativeRounds; ++round)
    {
        const auto seed = firstRepresentativeSeed + 10 * round;
        INFO ("seed " << seed);
        mergeLines (reached, representative, seed, r.temp.folder.getChildFile ("Sounds"));
    }

    reached.report();
    CHECK (countMergesDiffering() == differingBefore);
    CHECK (reached.merges == 4 * representativeRounds);
    CHECK (reached.choices == 3 * reached.countAll (reached.clashes));

    // Its devices' values, a note and a track changed on both lines: those areas' choosers reached.
    for (const auto* area : { "device", "note", "track", "curve", "chord lane" })
        CHECK_MESSAGE (reached.choosers.count (area) > 0, std::string (area));
}

TEST_CASE ("Merged as states: two lines that share no version merge from no parting as the tree form merges them from an empty song")
{
    TemporaryFolder sounds;
    const auto differingBefore = countMergesDiffering();
    const auto comparedBefore = countMergesCompared();
    auto one = phazite::createSong();
    auto two = phazite::createSong();
    RandomEdits (*one, firstSeed + 7, sounds.folder).edit (sideEdits);
    RandomEdits (*two, firstSeed + 8, sounds.folder).edit (sideEdits);
    const auto ours = phazite::getSongState (*one);
    const auto theirs = asVersion (phazite::getSongState (*two));
    const auto lines = phazite::findChanges (juce::ValueTree (phazite::schema::PHAZITE), writeAsReference (theirs));
    auto next = std::max (ours.nextID, theirs.nextID);
    const auto merged = phazite::mergeSongs (std::nullopt, ours, theirs, lines, [&next] { return next++; });
    CHECK (countMergesCompared() == comparedBefore + 1);
    CHECK (countMergesDiffering() == differingBefore);
    checkSong (*copyAsOpened (*takeIn (ours, merged.song)));
}
