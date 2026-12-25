// SPDX-License-Identifier: AGPL-3.0-or-later
// Making a song like another as values (model/versions/internal/ApplySong.h) against the tree form it replaced
// (ReferenceApply.h): every call any test makes is compared already (ApplyAlike.h, TestMain.cpp); these make the calls on
// the songs that reach the most of the passes. Random songs that went on from each other, each made like the other whole,
// line by line and in their own part, with frozen tracks, containers, sidechains, pads' tracks, aliases, sends, macros,
// sections, chords and tempo changes among their edits; the representative song, with its plug-ins, made like random edits of
// itself and back; and a version read without one of its pieces, a plug-in's state or a run of notes or points, as a damaged
// store gives it, whose stand-ins leave what each held as the song has it, compared with the tree form given the tree the
// store joins. Each change is one step, whose Undo gives the song as it was and whose Redo the song as the change left it;
// every call here is undone and redone in both forms too (EveryApplyUndone). What the random songs' calls make is pinned
// as golden numbers too (tests/golden/versions/applies.json), recorded while the comparison passed.
#include "ApplyAlike.h"
#include "GoldenFiles.h"
#include "RandomEdits.h"
#include "ReferenceApply.h"
#include "ReferenceDiff.h"
#include "RepresentativeSong.h"
#include "SandboxedPlugins.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestPlugin.h"
#include "TreeForm.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/eq/Equalizer.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"
#include "model/base/internal/TracksValue.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/internal/Modulation.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/versions/internal/ApplySong.h"
#include "model/versions/internal/SongDiff.h"
#include "model/versions/internal/SongPieces.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace
{
using namespace phazite::test;

juce::String writeText (const phazite::SongState& state)
{
    juce::MemoryOutputStream out;
    phazite::writeProjectText (out, state);
    return out.toString();
}

juce::String writeText (const phazite::Song& song)
{
    return writeText (phazite::getSongState (song));
}

// The songs the random songs' case makes, pinned as golden numbers (tests/golden/versions/applies.json) while each call is
// compared with the tree form's: for each change in order, what it was and the song after it (takeSongFingerprint():
// GoldenFiles.h, the sounds' folder as $PROJECT). Recorded while a case holds one (Pinning).
struct Pinned
{
    juce::File soundsFolder;
    juce::StringArray lines;

    void add (const juce::String& what, const phazite::Song& song)
    {
        const auto after = takeSongFingerprint (phazite::getSongState (song), soundsFolder);
        lines.add ("    [ " + juce::JSON::toString (what) + ", " + juce::JSON::toString (after.sha256) + ", "
                   + juce::String ((juce::uint64) after.length) + " ]");
    }

    // The golden file's text: what it is, then the changes.
    juce::String write() const
    {
        return "{\n  \"about\": \"The songs ApplyAlikeTests.cpp's random songs are made like each other into, as golden numbers: for "
               "each change, what it was and the song after it, its normalised text by the first 16 digits of its SHA-256 and its "
               "length. Regenerate with PHAZITE_UPDATE_GOLDEN=1 (CLAUDE.md).\",\n  \"changes\": [\n"
               + lines.joinIntoString (",\n") + "\n  ]\n}\n";
    }
};

Pinned* pinning = nullptr;

// What a case pins while it lasts.
struct Pinning
{
    explicit Pinning (Pinned& pinned) { pinning = &pinned; }
    ~Pinning() { pinning = nullptr; }
    Pinning (const Pinning&) = delete;
    Pinning& operator= (const Pinning&) = delete;
};

// A change made in one step of its own, compared with the tree form as every call is; then its Undo gives the song as it was,
// and its Redo the song as the change left it.
void checkStep (phazite::Song& song, const juce::String& what, const std::function<void()>& change)
{
    INFO (what);
    const auto before = writeSong (song, SongPart::undoable);
    const auto steps = song.getHistory().countDone();

    {
        const phazite::UndoStep step (song, what);
        change();
    }

    const auto after = writeSong (song, SongPart::undoable);

    if (pinning != nullptr)
        pinning->add (what, song);

    if (song.getHistory().countDone() == steps)
    {
        CHECK (describeSongDifferences (before, after).isEmpty()); // no step: nothing that a step keeps changed
        return;
    }

    phazite::undo (song);
    const auto undone = describeSongDifferences (before, writeSong (song, SongPart::undoable));
    INFO ("after its Undo: " << undone.joinIntoString ("; "));
    CHECK (undone.isEmpty());
    phazite::redo (song);
    const auto redone = describeSongDifferences (after, writeSong (song, SongPart::undoable));
    INFO ("after its Redo: " << redone.joinIntoString ("; "));
    CHECK (redone.isEmpty());
}

// Every track of either song, the tracks that stand in, each once by its ID, and the master's line by its flag: what a line's
// restore is asked for. The song's in its order, then the other's in its order, then any other the other's map holds by its
// ID: never in the map's own order, which is its hash's (std::hash, a different function in each standard library).
std::vector<phazite::ChannelRef> getLines (const phazite::Song& song, const phazite::SongState& other, const phazite::StandIns& standIns)
{
    std::set<std::uint64_t> seen;
    std::vector<phazite::ChannelRef> lines;
    const auto add = [&seen, &lines] (phazite::TrackID id)
    {
        if (seen.insert (id.getRaw()).second)
            lines.push_back ({ .track = id });
    };

    for (const auto id : phazite::getTrackIDs (song))
        add (id);

    for (const auto id : phazite::makeTrackOrder (other.tracks).order)
        add (id);

    std::set<std::uint64_t> rest; // sorted
    for (const auto& entry : other.tracks.tracks)
        rest.insert (entry.first);

    for (const auto id : rest)
        add (phazite::TrackID::fromRaw (id));

    for (const auto& standIn : standIns.all)
        if (standIn.type == phazite::schema::TRACK.getName())
            add (phazite::TrackID::fromRaw (standIn.id));

    lines.push_back ({ .onMaster = true });
    return lines;
}

// The lines a version's stand-ins reach, among getLines()': each track named on a stand-in's path (the channel that holds
// it), a TRACK stand-in's own, each channel of either song that holds what a CURVE stand-in automates (every line where none
// does), and the master; and the first line of the rest, which they don't reach.
std::vector<phazite::ChannelRef> getLinesReached (const phazite::Song& song, const phazite::SongState& other,
                                                  const phazite::StandIns& standIns)
{
    const auto all = getLines (song, other, standIns);
    const auto now = phazite::getSongState (song);
    std::set<std::uint64_t> reached; // the tracks', by their IDs: the master's line is always reached
    const auto isReached = [&reached] (phazite::ChannelRef line) { return line.onMaster || reached.count (line.track.getRaw()) > 0; };

    for (const auto& standIn : standIns.all)
    {
        if (standIn.type == phazite::schema::TRACK.getName())
            reached.insert (standIn.id);

        for (const auto& step : standIn.path)
            if (step.startsWith (phazite::schema::TRACK.toString() + ":"))
                reached.insert ((std::uint64_t) step.fromFirstOccurrenceOf (":", false, false).getLargeIntValue());

        if (! standIn.parameter.has_value())
            continue;

        const auto device = standIn.parameter->device.getRaw();
        auto found = false;

        for (const auto line : all)
        {
            const auto holds = [&] (const phazite::SongState& state)
            {
                const auto ids = line.onMaster ? phazite::getMasterAutomatableIDs (state) : phazite::getAutomatableIDs (state, line.track);
                return ids.count (device) > 0;
            };

            if (holds (now) || holds (other))
            {
                reached.insert (line.track.getRaw());
                found = true;
            }
        }

        if (! found)
            for (const auto line : all)
                reached.insert (line.track.getRaw());
    }

    std::vector<phazite::ChannelRef> lines;
    auto oneNotReached = false;

    for (const auto line : all)
    {
        if (isReached (line))
            lines.push_back (line);
        else if (! std::exchange (oneNotReached, true))
            lines.push_back (line);
    }

    return lines;
}

// One song made like another every way the versions make it, each change a step of its own: the song's own and each line
// (getLines(); those the stand-ins reach and one more where asked: getLinesReached()) each on a copy of the song as it was,
// made of its state, then the whole song on the song itself.
void makeLikeEveryWay (phazite::Song& song, const phazite::SongState& other, const phazite::StandIns& standIns = {},
                       bool linesReached = false)
{
    const auto then = phazite::getSongState (song);
    const auto copy = [&then, &song] { return phazite::makeSong (then, {}, song.getCacheFolder()); };

    {
        const auto each = copy();
        checkStep (*each, "the song's own", [&] { phazite::makeSongOwnLike (*each, other, standIns); });
    }

    for (const auto line : linesReached ? getLinesReached (song, other, standIns) : getLines (song, other, standIns))
    {
        // Named by its track's ID, the master's line by the song's master's, as the golden file records each step.
        const auto each = copy();
        const auto named = line.onMaster ? phazite::getMasterID (song) : line.track;
        checkStep (*each, "the line of track " + juce::String ((juce::uint64) named.getRaw()),
                   [&]
                   {
                       if (! phazite::givesTrackIDsHeldElsewhere (*each, line, other, standIns))
                           phazite::makeTrackLike (*each, line, other, standIns);
                   });
    }

    checkStep (song, "the whole song", [&] { phazite::makeSongLike (song, other, standIns); });
}

phazite::Song::Ptr makeRandomSong (juce::int64 seed, const juce::File& sounds, const juce::File& cache, int edits)
{
    auto song = phazite::createSong();
    song->setCacheFolder (cache.getChildFile (juce::String (seed))); // for its frozen tracks' files
    RandomEdits random (*song, seed, sounds);
    random.freezes = true;
    random.edit (edits);
    return song;
}

// A song that went on from another, its own song again, its frozen tracks' files where the other's are.
phazite::Song::Ptr goOnFrom (const phazite::Song& song, juce::int64 seed, const juce::File& sounds, int edits)
{
    auto next = phazite::makeSong (phazite::getSongState (song), {}, song.getCacheFolder());
    RandomEdits random (*next, seed, sounds);
    random.freezes = true;
    random.edit (edits);
    return next;
}

// What a store holding these pieces reads.
phazite::ReadPiece makeReader (const phazite::SongPieces& held)
{
    return [&held] (const juce::String& name)
    {
        const auto found = held.pieces.find (name);
        return found != held.pieces.end() ? std::optional<juce::MemoryBlock> (found->second) : std::nullopt;
    };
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

// In the golden suite too: the songs these calls make are pinned as golden numbers (Pinned).
TEST_CASE ("Applied as values: random songs that went on from each other are made like each other as the tree form makes them"
           * doctest::test_suite ("golden"))
{
    const EveryApplyUndone undone;
    TemporaryFolder sounds, cache;
    const auto comparedBefore = countAppliesCompared();
    const auto differingBefore = countAppliesDiffering();
    Pinned pinned { sounds.folder, {} };
    const Pinning pinningThem (pinned);
    const FingerprintTexts texts; // what a pin that doesn't match shows

    for (int i = 0; i < 12; ++i)
    {
        const auto seed = 20261207 + i;
        INFO ("seed " << seed);
        const auto a = makeRandomSong (seed, sounds.folder, cache.folder, 40);
        const auto b = goOnFrom (*a, seed + 1000000, sounds.folder, 20);
        const auto stateOfA = phazite::getSongState (*a);
        const auto stateOfB = phazite::getSongState (*b);

        // Each way: A like B, then B like A as it was.
        makeLikeEveryWay (*a, stateOfB);
        makeLikeEveryWay (*b, stateOfA);

        // And a branch's song switched to in place.
        const auto c = phazite::makeSong (stateOfA, {}, a->getCacheFolder());
        phazite::makeSongTheSame (*c, stateOfB);
        CHECK (writeText (*c) == writeText (stateOfB));
        phazite::makeSongTheSame (*c, stateOfA);
    }

    CHECK (countAppliesCompared() > comparedBefore);
    CHECK (countAppliesDiffering() == differingBefore);

    // And what they made, as the golden numbers pinned it.
    checkGoldenText (
        "versions/applies.json", pinned.write(),
        [] (const juce::String& expected, const juce::String& actual) { return compareLines (expected, actual, 40); }, texts);
}

TEST_CASE ("Applied as values: the representative song, with its plug-ins, is made like random edits of itself and back as the "
           "tree form makes it")
{
    const EveryApplyUndone undone;
    RepresentativeProject r;
    auto& song = r.project->getSong();
    const auto representative = phazite::getSongState (song);
    const auto differingBefore = countAppliesDiffering();

    for (int i = 0; i < 4; ++i)
    {
        const auto seed = 20261208 + i;
        INFO ("seed " << seed);
        // The song (the representative song) made like an edited copy of itself, then like itself again.
        const auto copy = phazite::makeSong (representative, {}, song.getCacheFolder());
        RandomEdits (*copy, seed, r.temp.folder.getChildFile ("Sounds")).edit (30);
        makeLikeEveryWay (song, phazite::getSongState (*copy));
        makeLikeEveryWay (song, representative);
    }

    // A new song made like it, and it made like a new song.
    const auto fresh = phazite::createSong();
    makeLikeEveryWay (*fresh, representative);
    makeLikeEveryWay (song, phazite::makeNewSong());
    CHECK (countAppliesDiffering() == differingBefore);
}

TEST_CASE ("Applied as values: a version read without one of its pieces, a plug-in's state or a run of notes or points leaves "
           "what each held as the song has it, as the tree form given the tree the store joins does")
{
    RepresentativeProject r;
    auto& song = r.project->getSong();
    const auto sounds = r.temp.folder.getChildFile ("Sounds");

    // A clip of many notes and a curve of many points, each cut into runs of its own; and the plug-ins' states stored, each
    // cut as bytes of its own.
    {
        const phazite::UndoStep step (song, "Long Clip and Curve");
        const auto track = phazite::insertPlainTrack (song, {});
        const auto clip = addMidiClip (song, track, { at (0.0), at (400.0) }, "Long");
        REQUIRE (clip.isValid());

        for (int i = 0; i < 400; ++i)
            addMidiNote (song, clip, 36 + i % 48, at (i), lasting (0.5), 40 + i % 80);

        const auto volume = phazite::getAutomatableParameters (song, track).front();

        for (int i = 0; i < 400; ++i)
            phazite::addPoint (song, volume, { at (i), (float) (i % 10) / 10.0f, 0.0f });
    }

    song.storeDeviceStates();
    dispatchPendingMessages();
    const auto version = phazite::getSongState (song);
    const auto pieces = phazite::splitSong (version);

    // The song now: the representative song edited on.
    RandomEdits (song, 20261209, sounds).edit (30);
    const auto now = phazite::getSongState (song);

    // Each piece lost alone, as a store that lacks it reads the version: what it loses (a plug-in's state, a run, or a piece
    // whose element a stand-in takes the place of), and the first stand-in's type for a piece.
    struct Loss
    {
        juce::String name, kind;
    };

    std::vector<Loss> losses;
    std::map<juce::String, int> takenOfKind;

    const auto readWithout = [&pieces] (const juce::String& lost)
    {
        auto damaged = pieces;
        damaged.pieces.erase (lost);
        return damaged;
    };

    for (const auto& [name, block] : pieces.pieces)
    {
        if (name == pieces.song)
            continue;

        const auto damaged = readWithout (name);
        std::vector<phazite::MissingPiece> missing;
        const auto inPart = phazite::joinSongInPart (damaged.song, makeReader (damaged), nullptr, &missing);

        if (! inPart.has_value() || missing.empty() || inPart->standIns.empty())
            continue;

        const auto& path = missing.front().path; // where, then what was lost there
        const auto piece = path[path.size() - 1];
        const auto type = inPart->standIns.all.front().type.toString();
        const auto kind = piece.startsWith (phazite::schema::versions::BYTES.toString()) ? "bytes of " + type
                          : piece == phazite::schema::versions::RUN.toString()           ? "run of " + type
                                                                                         : type;

        // Two plug-ins' states lost, each in turn, two runs of notes and two of points, and a piece of each other type.
        const auto most = kind.startsWith ("bytes") || kind.startsWith ("run") ? 2 : 1;

        if (takenOfKind[kind]++ < most)
            losses.push_back ({ name, kind });
    }

    // Each loss: the version read in part, against the tree the store joins (the tree form's); then the song now made like it
    // every way, each from the song now on its own, each call compared with the tree form given that tree (TreeGiven), its
    // Undo and Redo too (EveryApplyUndone).
    const EveryApplyUndone undone;
    const auto differingBefore = countAppliesDiffering();
    const auto undoneBefore = countAppliesUndone();
    const auto comparedBefore = countAppliesCompared();
    const auto givenBefore = countAppliesGivenTree();
    std::map<juce::String, int> standInsOfType;

    for (const auto& loss : losses)
    {
        INFO ("lost " << loss.kind << " " << loss.name);
        const auto damaged = readWithout (loss.name);
        std::vector<phazite::MissingPiece> missing, missingThere;
        const auto inPart = phazite::joinSongInPart (damaged.song, makeReader (damaged), nullptr, &missing);
        const auto tree = phazite::test::toTree (phazite::joinSong (damaged.song, makeReader (damaged), nullptr, &missingThere));
        REQUIRE (inPart.has_value());
        REQUIRE (tree.isValid());
        CHECK (missing.size() == missingThere.size());

        for (const auto& standIn : inPart->standIns.all)
            ++standInsOfType[standIn.type.toString()];

        const TreeGiven given (inPart->state, tree);
        makeLikeEveryWay (*phazite::makeSong (now, {}, song.getCacheFolder()), inPart->state, inPart->standIns, true);
    }

    juce::String counted;

    for (const auto& [type, count] : standInsOfType)
        counted << type << " " << count << "; ";

    juce::String kinds;

    for (const auto& loss : losses)
        kinds << loss.kind << "; ";

    MESSAGE ("Losses compared: " << (int) losses.size() << " (" << kinds << "); stand-ins by type: " << counted);

    // A plug-in's state lost (its device stands in), a run of notes (its clip) and of points (its curve), and a track's piece.
    CHECK (takenOfKind["bytes of DEVICE"] > 0);
    CHECK (takenOfKind["run of CLIP"] > 0);
    CHECK (takenOfKind["run of CURVE"] > 0);

    for (const auto* type : { "DEVICE", "CLIP", "CURVE", "TRACK" })
    {
        INFO ("stand-ins of type " << type);
        CHECK (standInsOfType[type] > 0);
    }

    // Every call compared was given the tree the store joins (TreeGiven matches the state by its address: a copy of it
    // would fall back to the state written with its stand-ins), and undone and redone.
    CHECK (countAppliesCompared() > comparedBefore);
    CHECK (countAppliesGivenTree() - givenBefore == countAppliesCompared() - comparedBefore);
    CHECK (countAppliesUndone() > undoneBefore);
    CHECK (countAppliesDiffering() == differingBefore);
}

TEST_CASE ("Applied as values: a state without its master leaves the song's master as it is")
{
    // The tree form takes a MASTER without its ID for no master, and its devices out: not compared.
    const AppliesNotCompared alone;
    auto song = phazite::createSong();
    const auto master = phazite::getMasterID (*song);

    // The master's fields, a device, a modulator, its switch (the master has no mute: its automation mode is its switches'
    // entry) and its view.
    {
        const phazite::UndoStep step (*song, "Master");
        phazite::test::addOwnDevice (*song, master, phazite::devices::Equalizer::typeID);
        phazite::setChannelVolume (*song, master, -3.0f);
        REQUIRE (phazite::addModulator (*song, master, phazite::ModulatorType::lfo).isValid());
    }

    phazite::setAutomationMode (*song, master, phazite::AutomationMode::latch);
    auto view = phazite::getTrackView (*song, master);
    view.height = 123;
    view.collapsed = true;
    phazite::setTrackView (*song, master, view);

    const auto masterBefore = phazite::getSongState (*song).tracks.master;
    const auto devicesBefore = phazite::getChannelDeviceValues (*song, master).size();
    const auto modulatorsBefore = phazite::getModulators (*song, master);
    const auto viewBefore = phazite::getTrackView (*song, master);
    REQUIRE (modulatorsBefore.size() == 1);
    REQUIRE (phazite::getAutomationMode (*song, master) == phazite::AutomationMode::latch);
    REQUIRE (viewBefore.height == std::optional<int> (123));

    const auto checkMaster = [&]
    {
        CHECK (phazite::getSongState (*song).tracks.master == masterBefore);
        CHECK (phazite::getChannelDeviceValues (*song, master).size() == devicesBefore);
        CHECK (phazite::getChannelVolume (*song, master) == doctest::Approx (-3.0f));
        CHECK (phazite::getModulators (*song, master) == modulatorsBefore);
        CHECK (phazite::getAutomationMode (*song, master) == phazite::AutomationMode::latch);
        CHECK (phazite::getTrackView (*song, master) == viewBefore);
    };

    auto other = phazite::getSongState (*phazite::createSong());
    other.tracks.master = phazite::TrackValue {};
    const ExpectedAssertion withoutMaster ("ApplySong.cpp");

    {
        INFO ("the whole song");
        const phazite::UndoStep step (*song, "Like");
        phazite::makeSongLike (*song, other);
    }

    checkMaster();

    {
        INFO ("the master's line");
        const phazite::UndoStep step (*song, "Line");
        phazite::makeTrackLike (*song, { .onMaster = true }, other);
    }

    checkMaster();

    // And switched to in place, outside the history.
    phazite::makeSongTheSame (*song, other);
    checkMaster();
#if JUCE_DEBUG
    CHECK (withoutMaster.getCount() >= 3);
#endif
}
