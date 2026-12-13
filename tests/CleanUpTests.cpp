// SPDX-License-Identifier: AGPL-3.0-or-later
// Clean Up Unused Audio... (model/project/UnusedAudio.h and its window, ui/shell/CleanUpPanel.h): the audio files in a
// project's Audio and Generated folders that neither its song, nor a version, nor a branch's song as it was left plays, and
// those ticked deleted.
#include "ButtonIntentWalk.h"
#include "HeldFile.h"
#include "TestClips.h"
#include "TestSong.h"
#include "TreeForm.h"
#include "UiTestHelpers.h"
#include "devices/drums/DrumSampler.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/AudioWork.h"
#include "model/arrangement/internal/Clips.h"
#include "model/base/RealPath.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/DrumKit.h"
#include "model/devices/internal/SamplerSound.h"
#include "model/devices/internal/Wavetables.h"
#include "model/project/UnusedAudio.h"
#include "model/project/internal/DawProject.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/AudioRecorder.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/SongPieces.h"
#include "model/versions/internal/VersionHistory.h"
#include "model/versions/internal/VersionStore.h"
#include "ui/shell/CleanUpPanel.h"

#include <algorithm>
#include <cstdint>

#if JUCE_WINDOWS
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>

    #include <string>
#endif

namespace
{
using namespace phazite::test;

void keepVersion (phazite::ProjectContext& context, const juce::String& name)
{
    REQUIRE (waitForVersionHistory (context));
    phazite::setVersionDraft (context, name, {});
    std::optional<juce::Result> result;
    REQUIRE (phazite::saveVersion (context, [&result] (juce::Result r) { result = r; }));
    REQUIRE (dispatchMessagesUntil ([&result] { return result.has_value(); }, versionHistoryTimeout));
    REQUIRE (result->wasOk());
    REQUIRE (waitForVersionHistory (context));
}

juce::String findBranch (const phazite::ProjectContext& context, const juce::String& name)
{
    for (const auto& branch : phazite::getBranches (context))
        if (branch.name == name)
            return branch.id;

    return {};
}

// A look for the unused audio, in the background as the window's and the Project view's are, waited for.
phazite::UnusedAudio lookForUnused (const phazite::ProjectContext& context)
{
    phazite::UnusedAudioFinder finder (context);
    finder.find();
    REQUIRE (dispatchMessagesUntil ([&finder] { return ! finder.isLooking() && finder.getFound().has_value(); }));
    return *finder.getFound();
}

juce::StringArray getNames (const std::vector<phazite::UnusedAudioFile>& files)
{
    juce::StringArray names;

    for (const auto& file : files)
        names.add (file.name);

    return names;
}

juce::StringArray getNames (const phazite::UnusedAudio& found)
{
    return getNames (found.files);
}

// Those of the files given that a look finds unused, deleted outright, in the background as the window's Delete deletes them,
// waited for: how many went, and why it refused, if it did.
phazite::UnusedAudioFinder::Deleted deleteUnusedSaying (phazite::ProjectContext& context, const juce::Array<juce::File>& files)
{
    phazite::UnusedAudioFinder finder (context);
    finder.find();
    REQUIRE (dispatchMessagesUntil ([&finder] { return ! finder.isLooking() && finder.getFound().has_value(); }));
    std::optional<phazite::UnusedAudioFinder::Deleted> deleted;
    finder.deleteUnused (context, files, phazite::Removal::outright,
                         [&deleted] (phazite::UnusedAudioFinder::Deleted result) { deleted = std::move (result); });
    REQUIRE (dispatchMessagesUntil ([&deleted] { return deleted.has_value(); }));
    CHECK_FALSE (context.isHoldingForWork());
    return *deleted;
}

int deleteUnused (phazite::ProjectContext& context, const juce::Array<juce::File>& files)
{
    return deleteUnusedSaying (context, files).count;
}

// A song that plays one file, a version that plays another, a branch left with a third; and two files nothing plays, in
// Audio and in Generated, beside a file that isn't audio.
struct Files
{
    TestSong s;
    TemporaryFolder sounds;
    phazite::TrackID track = s.addTrack ("Audio");

    Files()
    {
        s.addAudioClip (track, writeSound (sounds.folder.getChildFile ("Played.wav"), 0.5), 0.0);
        const auto kept = s.addAudioClip (track, writeSound (sounds.folder.getChildFile ("Kept.wav"), 0.5), 4.0);
        keepVersion (s.context, "Both");

        REQUIRE (phazite::test::finished (s.context, [&] { return phazite::newBranch (s.context, {}, s.save); }));
        s.addAudioClip (s.firstTrack, writeSound (sounds.folder.getChildFile ("Tried.wav"), 0.5), 8.0);
        REQUIRE (phazite::test::finished (
            s.context, [&]
            { return phazite::switchBranch (s.context, findBranch (s.context, "main"), s.save); })); // Tried: on the branch, as it was left

        s.select (kept);
        s.run ("edit.delete"); // Kept: in the version alone

        writeSound (s.getProject().getAudioFolder().getChildFile ("Old take.wav"), 0.5);
        writeSound (s.getProject().getGeneratedFolder().getChildFile ("Leftover.wav"), 0.5);
        s.getProject().getAudioFolder().getChildFile ("Notes.txt").replaceWithText ("not audio");
    }
};
} // namespace

TEST_CASE ("Clean Up lists the audio nothing plays: not the song's, nor a version's, nor a branch's as it was left")
{
    Files p;
    REQUIRE (phazite::canCleanUpAudio (p.s.context));
    const auto unused = lookForUnused (p.s.context).files;
    CHECK (getNames (unused) == juce::StringArray ("Audio/Old take.wav", "Generated/Leftover.wav"));
    CHECK (unused[0].size == unused[0].file.getSize());

    // Those given that are still unused go; one the song plays stays, even if asked for.
    const auto played = p.s.getProject().getAudioFolder().getChildFile ("Played.wav");
    REQUIRE (played.existsAsFile());
    CHECK (deleteUnused (p.s.context, { unused[0].file, played }) == 1);
    CHECK_FALSE (unused[0].file.existsAsFile());
    CHECK (unused[1].file.existsAsFile());
    CHECK (played.existsAsFile());
    CHECK (getNames (lookForUnused (p.s.context)) == juce::StringArray ("Generated/Leftover.wav"));
}

TEST_CASE ("A look for unused audio that the song outran is looked again rather than shown")
{
    // A look begun before a file in the Audio folder was put on a track counted it unused once it was done, which the
    // Project view showed ("2 files" where one was: seen under load in ProjectViewTests.cpp).
    TestSong s;
    const auto track = s.addTrack ("Audio");
    s.saveWithPluginStates(); // a folder of its own
    REQUIRE (waitForVersionHistory (s.context));
    const auto take = writeSound (s.getProject().getAudioFolder().getChildFile ("Take.wav"), 0.5);
    REQUIRE (phazite::canCleanUpAudio (s.context));

    phazite::UnusedAudioFinder finder (s.context);
    finder.find(); // what the song plays taken now: not the take
    s.addAudioClip (track, take, 0.0);
    REQUIRE (dispatchMessagesUntil ([&finder] { return ! finder.isLooking() && finder.getFound().has_value(); }));
    CHECK (getNames (*finder.getFound()).isEmpty());
}

TEST_CASE ("Clean Up keeps the audio that the project file as saved, its autosave or a backup plays")
{
    // The audit's model-project-services 13: what the file on the disk, the autosave and the backups play is in use too, so
    // that closing without saving, restoring the autosave or opening a backup never finds its sounds gone.
    TestSong s;
    const auto track = s.addTrack ("Audio");
    auto& project = s.getProject();
    const auto add = [&s, track] (const char* name)
    { return s.addAudioClip (track, writeSound (s.getSoundsFolder().getChildFile (name), 0.5), 0.0); };

    const auto remove = [&s] (phazite::ClipID clip)
    {
        s.select (clip);
        s.run ("edit.delete");
    };

    // In a backup alone: saved, taken out and saved again.
    const auto backedUp = add ("Backed up.wav");
    REQUIRE (project.save().wasOk());
    remove (backedUp);
    REQUIRE (project.save().wasOk());

    // In the project file as saved alone: saved, then taken out without a save.
    const auto saved = add ("Saved.wav");
    REQUIRE (project.save().wasOk());
    remove (saved);

    // In the autosave alone: written there, then taken out.
    const auto autosaved = add ("Autosaved.wav");
    REQUIRE (project.autosave().wasOk());
    remove (autosaved);

    writeSound (project.getAudioFolder().getChildFile ("Old take.wav"), 0.5);
    CHECK (getNames (lookForUnused (s.context)) == juce::StringArray ("Audio/Old take.wav"));
}

TEST_CASE ("Clean Up and an import keep every file the song plays: each clip's by its ID, and its sampler's, pads' and tables'")
{
    // What the song plays is read from its clips by their IDs (AudioClips.h: findAudioFilePaths()), not from its tree, which
    // is to hold them no more: a look that found no clip there would offer every clip's file, and an
    // import would delete every file it unpacked. Its devices' files are read from their sounds as before. Neither the
    // project file as saved nor a version holds these clips and devices, so the song alone keeps their files.
    TestSong s;
    s.setTempo (120.0);
    auto* song = phazite::findSong (s.context);
    const auto other = s.addTrack ("Other");
    const auto folded = s.addTrack ("Folded");
    const auto takes = s.addTrack ("Takes");
    s.addBus ("Bus", { folded });
    const auto sound = [&s] (const char* name) { return writeSound (s.getSoundsFolder().getChildFile (name), 0.5); };

    const auto first = s.addAudioClip (s.firstTrack, sound ("First.wav"), 0.0);
    s.addAudioClip (other, sound ("Second.wav"), 0.0);
    const auto alias = s.copyClip (first, 4.0, true);
    phazite::moveClip (s.context, alias, at (4.0), other);
    s.addAudioClip (folded, sound ("Folded.wav"), 0.0);

    // A clip recorded round a loop of a second three times, its file in the Audio folder, as the recorder writes one.
    {
        constexpr std::int64_t second = 48000;
        phazite::TakePlace take;
        take.sampleRate = (double) second;
        take.frames = 3 * second;
        take.firstFrame = take.start = 4 * second;
        take.stop = 7 * second;
        take.loop = phazite::TakeLoop { 4 * second, 5 * second };
        const auto file = writeSound (s.getProject().getAudioFolder().getChildFile ("Take.wav"), 3.0);
        const phazite::UndoStep step (*song, "Record");
        REQUIRE (phazite::placeTake (*song, takes, file, take).size() == 1);
    }

    // And the files the song's devices play, which no clip names: the sampler's sound, a drum pad's two layers and a synth's
    // oscillator's table, each copied into the Audio folder as the device's file (Import.h). A function that read the clips
    // alone would offer each of them as unused.
    const auto sampler = s.setInstrument (s.addTrack ("Sampler"), phazite::devices::Sampler::typeID);
    REQUIRE (phazite::setSampleFile (*song, sampler, sound ("Vox.wav")));
    const auto drums = s.setInstrument (s.addTrack ("Drums"), phazite::devices::DrumSampler::typeID);
    REQUIRE (phazite::setPadSound (*song, drums, 36, sound ("Kick.wav")));
    REQUIRE (phazite::setPadSound (*song, drums, 36, sound ("Kick Layer.wav"), 1));
    const auto synth = s.setInstrument (s.addTrack ("Synth"), phazite::devices::Synth::typeID);
    REQUIRE (phazite::setWavetableFile (*song, synth, 1, sound ("Table.wav")));

    const auto unused = writeSound (s.getProject().getAudioFolder().getChildFile ("Unused.wav"), 0.5);
    const juce::StringArray played { "Audio/First.wav", "Audio/Second.wav", "Audio/Folded.wav",     "Audio/Take.wav",
                                     "Audio/Vox.wav",   "Audio/Kick.wav",   "Audio/Kick Layer.wav", "Audio/Table.wav" };

    // Every clip's file, each once, from the clips themselves: none found would fail here, not pass.
    const auto checkPaths = [&s, other, folded, takes]
    {
        const auto& now = *phazite::findSong (s.context);
        const auto clips = phazite::getClipValues (now);
        REQUIRE (clips.size() == 5);
        const auto count = [&clips] (auto&& isIt) { return std::count_if (clips.begin(), clips.end(), isIt); };
        CHECK (count ([] (const phazite::ClipValue& clip) { return clip.link != 0; }) == 2);
        CHECK (count ([other] (const phazite::ClipValue& clip) { return clip.track == other; }) == 2);
        CHECK (count ([folded] (const phazite::ClipValue& clip) { return clip.track == folded; }) == 1);
        CHECK (count ([takes] (const phazite::ClipValue& clip) { return clip.track == takes && clip.takes == 3; }) == 1);
        auto paths = phazite::findAudioFilePaths (now);

        for (const auto& clip : clips)
        {
            INFO ("clip " << clip.id.getRaw() << ": " << clip.sound.file);
            CHECK (clip.isAudio());
            CHECK (clip.sound.file.isNotEmpty());
            CHECK (paths.contains (clip.sound.file));
        }

        paths.sort (false);
        return paths;
    };

    // What a look offers of the Audio folder. A render Phazite made for a clip in the background (the Generated folder) and
    // no longer uses is offered too, sooner or later as the machine has it: that is another case's subject. And while the
    // project's history is busy (just after a reopen, as CI's release build met it here) Clean Up doesn't look (a version
    // or an automatic save is being written: find() is refused and finds nothing) or looks and offers nothing (a version
    // can't be read whole yet, so what it plays is unknown). So this looks again until Clean Up can look and every version
    // reads; why it couldn't, what it couldn't read and what it offered are in a failure's message.
    std::string offered, unreadable, refused;
    CAPTURE (offered);
    CAPTURE (unreadable);
    CAPTURE (refused);
    const auto lookInAudioFolder = [&s, &offered, &unreadable, &refused]
    {
        phazite::UnusedAudioFinder finder (s.context);
        bool asked = false;
        const auto readsEveryVersion = [&s, &finder, &asked, &unreadable, &refused]
        {
            if (finder.isLooking())
                return false;

            if (asked && finder.getFound().has_value())
            {
                unreadable = finder.getFound()->unreadable.joinIntoString ("; ").toStdString();

                if (finder.getFound()->unreadable.isEmpty())
                    return true;
            }

            // Not looked yet, refused, or a version unread: again, once Clean Up can.
            refused = phazite::getWhyNotCleanUpAudio (s.context).toStdString();
            asked = refused.empty();

            if (asked)
                finder.find();

            return false;
        };
        CHECK (dispatchMessagesUntil (readsEveryVersion));
        const auto all = finder.getFound().has_value() ? getNames (*finder.getFound()) : juce::StringArray();
        offered = all.joinIntoString (", ").toStdString();
        juce::StringArray inAudio;

        for (const auto& name : all)
            if (name.startsWith ("Audio/"))
                inAudio.add (name);

        return inAudio;
    };

    auto sortedPlayed = played;
    sortedPlayed.sort (false);
    CHECK (checkPaths() == sortedPlayed);
    REQUIRE (phazite::canCleanUpAudio (s.context));
    CHECK (lookInAudioFolder() == juce::StringArray ("Audio/Unused.wav"));

    // The same after a save and a reopen, from the clips the song opened with.
    s.reopen();
    REQUIRE (waitForVersionHistory (s.context));
    CHECK (checkPaths() == sortedPlayed);
    dispatchMessagesUntil ([&s] { return phazite::canCleanUpAudio (s.context); }); // the history may still be writing
    REQUIRE_MESSAGE (phazite::canCleanUpAudio (s.context), phazite::getWhyNotCleanUpAudio (s.context).toStdString());
    CHECK (lookInAudioFolder() == juce::StringArray ("Audio/Unused.wav"));

    // An import's unpacked audio that no clip plays goes; what a clip plays stays (model/project/internal/DawProject.h).
    const auto& reopened = *phazite::findSong (s.context);
    const auto unpackedUnused = writeSound (s.getProject().getAudioFolder().getChildFile ("Unpacked.wav"), 0.5);
    phazite::UnpackedAudio unpacked;
    unpacked.made.push_back (unpackedUnused);

    for (const auto clip : phazite::getAllClips (reopened))
        unpacked.made.push_back (phazite::getClipFile (reopened, clip));

    const juce::StringArray devicesPlay { "Audio/Vox.wav", "Audio/Kick.wav", "Audio/Kick Layer.wav", "Audio/Table.wav" };

    for (const auto& path : devicesPlay)
        unpacked.made.push_back (s.getProject().getFile().getSiblingFile (path));

    phazite::forgetUnusedAudio (unpacked, reopened);
    CHECK_FALSE (unpackedUnused.existsAsFile());

    for (const auto clip : phazite::getAllClips (reopened))
        CHECK (phazite::getClipFile (reopened, clip).existsAsFile());

    for (const auto& path : devicesPlay)
    {
        INFO (path);
        CHECK (s.getProject().getFile().getSiblingFile (path).existsAsFile());
    }

    // And Delete deletes the unused file alone, however many are asked for.
    juce::Array<juce::File> every { unused };

    for (const auto& path : played)
        every.add (s.getProject().getFile().getSiblingFile (path));

    REQUIRE (waitForVersionHistory (s.context));
    REQUIRE_MESSAGE (phazite::canCleanUpAudio (s.context), phazite::getWhyNotCleanUpAudio (s.context).toStdString());
    CHECK (deleteUnused (s.context, every) == 1);
    CHECK_FALSE (unused.existsAsFile());

    for (const auto& path : played)
        CHECK (s.getProject().getFile().getSiblingFile (path).existsAsFile());
}

TEST_CASE ("Clean Up keeps the audio that Local History, and the versions Recover Lost Versions brings back, still play")
{
    // Known bug 61: only the commits on branches and the songs left on branches counted, so that restoring a snapshot, or a
    // commit recovered, found its sounds deleted.
    TestSong s;
    const auto track = s.addTrack ("Audio");
    auto& project = s.getProject();
    auto* history = phazite::getVersionHistory (s.context);
    const auto remove = [&s] (phazite::ClipID clip)
    {
        s.select (clip);
        s.run ("edit.delete");
    };

    keepVersion (s.context, "Before");

    // In a snapshot of Local History alone: taken, then the clip taken out, the project saved without it.
    const auto snapshotted = s.addAudioClip (track, writeSound (s.getSoundsFolder().getChildFile ("Snapshotted.wav"), 0.5), 0.0);
    REQUIRE (waitForVersionHistory (s.context));
    history->takeSnapshot ("auto");
    REQUIRE (waitForVersionHistory (s.context));
    REQUIRE (phazite::getSnapshots (s.context).size() == 1);
    remove (snapshotted);

    // In a commit no branch holds any more alone: committed, the commit undone, the clip taken out.
    const auto undone = s.addAudioClip (track, writeSound (s.getSoundsFolder().getChildFile ("Undone.wav"), 0.5), 0.0);
    keepVersion (s.context, "Undone");
    REQUIRE (phazite::test::finished (s.context, [&] { return phazite::undoLastCommit (s.context); }));
    remove (undone);
    REQUIRE (project.save().wasOk());
    project.getFolder().getChildFile ("Backups").deleteRecursively(); // what they play counts too (the test before)

    writeSound (project.getAudioFolder().getChildFile ("Old take.wav"), 0.5);
    CHECK (getNames (lookForUnused (s.context)) == juce::StringArray ("Audio/Old take.wav"));

    // Deleting them is refused alike: they are still in use.
    const auto snapshottedFile = project.getAudioFolder().getChildFile ("Snapshotted.wav");
    const auto undoneFile = project.getAudioFolder().getChildFile ("Undone.wav");
    REQUIRE (snapshottedFile.existsAsFile());
    REQUIRE (undoneFile.existsAsFile());
    CHECK (deleteUnused (s.context, { snapshottedFile, undoneFile }) == 0);
    CHECK (snapshottedFile.existsAsFile());
    CHECK (undoneFile.existsAsFile());

    // And so they play: the snapshot restored, and the commit recovered, hold them.
    const auto snapshot = phazite::test::toTree (history->readSnapshot (phazite::getSnapshots (s.context).front().time));
    CHECK (phazite::findAudioFilePaths (snapshot).contains ("Audio/Snapshotted.wav"));
}

TEST_CASE (
    "Clean Up follows the versions' 30 days: what an undone version and a deleted branch's song play is kept, then offered once they went")
{
    // Clean Up keeps the audio of every version the store still holds, and of the songs kept without a version as the rule
    // keeps them (Local History thinned, a deleted branch's song for 30 days): never less than Recover Lost Versions can
    // bring back, so that no recoverable version finds its audio deleted; and once the sweep let a version go, its audio is
    // offered. With the sweep letting go (off in the product: then nothing is offered, as the store keeps every version).
    phazite::test::SweepLetsGo letGo;
    VersionsTime clock (juce::Time::currentTimeMillis());
    TestSong s;
    const auto track = s.addTrack ("Audio");
    auto& project = s.getProject();
    keepVersion (s.context, "Before");

    // Left on a branch that is then deleted.
    REQUIRE (phazite::test::finished (s.context, [&] { return phazite::newBranch (s.context, {}, s.save); }));
    s.addAudioClip (track, writeSound (s.getSoundsFolder().getChildFile ("Tried.wav"), 0.5), 0.0);
    REQUIRE (
        phazite::test::finished (s.context, [&] { return phazite::switchBranch (s.context, findBranch (s.context, "main"), s.save); }));
    REQUIRE (waitForVersionHistory (s.context));
    REQUIRE (phazite::deleteBranch (s.context, findBranch (s.context, "idea-2")));

    // In a version that was undone, the clip taken out after.
    const auto undone = s.addAudioClip (track, writeSound (s.getSoundsFolder().getChildFile ("Undone.wav"), 0.5), 0.0);
    keepVersion (s.context, "Undone");
    REQUIRE (phazite::test::finished (s.context, [&] { return phazite::undoLastCommit (s.context); }));
    s.select (undone);
    s.run ("edit.delete");
    REQUIRE (project.save().wasOk());
    project.getFolder().getChildFile ("Backups").deleteRecursively();

    REQUIRE (phazite::getLostVersions (s.context).size() == 2);
    CHECK (getNames (lookForUnused (s.context)).isEmpty());

    // Five weeks on, the project opened once a week and its store swept: nothing can bring them back, and their audio is
    // offered.
    openEachWeek (s, clock, 35.0);
    REQUIRE (phazite::getLostVersions (s.context).empty());
    CHECK (getNames (lookForUnused (s.context)) == juce::StringArray ("Audio/Tried.wav", "Audio/Undone.wav"));
}

TEST_CASE ("Clean Up offers nothing while a version a log names from the last 30 days can't be read")
{
    // Another computer undid a version whose pack hasn't arrived here (or is held as the store opens): what it plays is
    // unknown, and Recover Lost Versions may bring it back once it can be read.
    TestSong s;
    s.addTrack ("Audio");
    keepVersion (s.context, "Before");
    writeSound (s.getProject().getAudioFolder().getChildFile ("Old take.wav"), 0.5);
    CHECK (getNames (lookForUnused (s.context)) == juce::StringArray ("Audio/Old take.wav"));

    {
        phazite::VersionStore elsewhere (phazite::getVersionsFolder (*phazite::findSong (s.context)), "computer-b");
        REQUIRE (elsewhere.logBranchMove ("their-branch", juce::String::repeatedString ("d", 64), {}, "undo", "theirs"));
    }

    const auto found = lookForUnused (s.context);
    CHECK (found.files.empty());
    CHECK_FALSE (found.unreadable.isEmpty());
}

TEST_CASE ("Clean Up offers nothing while a song another computer kept can't be read whole, and offers again once its pieces arrive")
{
    // The review of known bug 61: computer B records Take.wav and leaves it on a branch; the take and B's working.xml reach
    // this computer before B's pack does. The take must never be offered, nor deleted (which a sync program would carry
    // back to B).
    TestSong s;
    const auto track = s.addTrack ("Audio");
    keepVersion (s.context, "Before");
    auto& song = *phazite::findSong (s.context);
    const auto take = s.addAudioClip (track, writeSound (s.getSoundsFolder().getChildFile ("Take.wav"), 0.5), 0.0);
    const auto theirs = phazite::splitSong (phazite::test::copyWholeSong (song));
    s.select (take);
    s.run ("edit.delete"); // played here no more: only B's song left on its branch plays it
    REQUIRE (s.getProject().save().wasOk());
    s.getProject().getFolder().getChildFile ("Backups").deleteRecursively(); // what they play counts too (a test above)
    writeSound (s.getProject().getAudioFolder().getChildFile ("Old take.wav"), 0.5);
    REQUIRE (waitForVersionHistory (s.context));

    const auto versions = s.getProject().getFolder().getChildFile ("Versions");
    phazite::VersionStore other (versions, "computer-b");
    phazite::BranchRecord left;
    left.id = "b-branch";
    left.name = "b-idea";
    left.head = phazite::getLastVersion (s.context)->id;
    left.working = theirs.song; // its pieces still on their way
    left.changed = 1;
    REQUIRE (other.writeBranch (left));

    const auto takeFile = s.getProject().getAudioFolder().getChildFile ("Take.wav");
    REQUIRE (takeFile.existsAsFile());
    auto found = lookForUnused (s.context);
    CHECK (found.files.empty());
    REQUIRE (found.unreadable.size() == 1);
    CHECK (found.unreadable[0].contains ("computer-b"));
    const auto refused = deleteUnusedSaying (s.context, { takeFile });
    CHECK (refused.count == 0);
    CHECK (refused.refused.isNotEmpty());
    CHECK (takeFile.existsAsFile());

    // B's pack arrives: its song read whole, the take is in use, the old take isn't.
    REQUIRE (other.writeSong (theirs));
    found = lookForUnused (s.context);
    CHECK (found.unreadable.isEmpty());
    CHECK (getNames (found) == juce::StringArray ("Audio/Old take.wav"));
    CHECK (deleteUnused (s.context, { takeFile }) == 0);
    CHECK (takeFile.existsAsFile());
}

TEST_CASE ("Clean Up offers nothing while a commit's pack can't be opened, and doesn't keep that answer for the next look")
{
    // The review of known bug 61: a piece that couldn't be read was kept as "not a commit" for as long as the history
    // lived, and its commit's files were offered at every look after.
    TestSong s;
    const auto track = s.addTrack ("Audio");
    keepVersion (s.context, "Before");
    const auto versions = s.getProject().getFolder().getChildFile ("Versions").getChildFile ("pieces");
    const auto before = versions.findChildFiles (juce::File::findFiles, false, "*.pack");
    const auto clip = s.addAudioClip (track, writeSound (s.getSoundsFolder().getChildFile ("Committed.wav"), 0.5), 0.0);
    keepVersion (s.context, "With it");
    auto packs = versions.findChildFiles (juce::File::findFiles, false, "*.pack");
    packs.removeValuesIn (before);
    REQUIRE (packs.size() == 1); // the commit's pack, with its record
    REQUIRE (phazite::test::finished (
        s.context, [&] { return phazite::undoLastCommit (s.context); })); // its commit on no branch, which Recover Lost Commits brings back
    s.select (clip);
    s.run ("edit.delete");
    REQUIRE (s.getProject().save().wasOk());
    s.getProject().getFolder().getChildFile ("Backups").deleteRecursively();
    REQUIRE (waitForVersionHistory (s.context));
    const auto committed = s.getProject().getAudioFolder().getChildFile ("Committed.wav");

    {
        const HeldFile held (packs[0]);

        if (! held.works())
            return;

        const auto found = lookForUnused (s.context);
        CHECK (found.files.empty());
        CHECK_FALSE (found.unreadable.isEmpty());
        CHECK (deleteUnused (s.context, { committed }) == 0);
    }

    // The pack can be opened again: the commit's record read, its file in use.
    const auto found = lookForUnused (s.context);
    CHECK (found.unreadable.isEmpty());
    CHECK (getNames (found).isEmpty());
    CHECK (deleteUnused (s.context, { committed }) == 0);
    CHECK (committed.existsAsFile());
}

TEST_CASE ("Clean Up offers nothing while a snapshot another computer took can't be read, its pack not arrived")
{
    // Computer B records Take.wav and a snapshot of its Local History holds it; B deletes the clip. B's history file and the
    // take reach this computer before B's pack does: the take must not be offered.
    TestSong s;
    const auto track = s.addTrack ("Audio");
    keepVersion (s.context, "Before");
    auto& song = *phazite::findSong (s.context);
    const auto take = s.addAudioClip (track, writeSound (s.getSoundsFolder().getChildFile ("Take.wav"), 0.5), 0.0);
    const auto theirs = phazite::splitSong (phazite::test::copyWholeSong (song));
    s.select (take);
    s.run ("edit.delete");
    REQUIRE (s.getProject().save().wasOk());
    s.getProject().getFolder().getChildFile ("Backups").deleteRecursively();
    writeSound (s.getProject().getAudioFolder().getChildFile ("Old take.wav"), 0.5);
    REQUIRE (waitForVersionHistory (s.context));

    phazite::VersionStore other (s.getProject().getFolder().getChildFile ("Versions"), "computer-b");
    REQUIRE (
        other.writeSnapshots ({ { juce::Time::currentTimeMillis(), phazite::getCurrentBranch (s.context)->id, theirs.song, "auto" } }));

    const auto takeFile = s.getProject().getAudioFolder().getChildFile ("Take.wav");
    auto found = lookForUnused (s.context);
    CHECK (found.files.empty());
    CHECK_FALSE (found.unreadable.isEmpty());
    CHECK (deleteUnused (s.context, { takeFile }) == 0);
    CHECK (takeFile.existsAsFile());

    // B's pack arrives: the snapshot read whole, the take is in use, the old take isn't.
    REQUIRE (other.writeSong (theirs));
    found = lookForUnused (s.context);
    CHECK (found.unreadable.isEmpty());
    CHECK (getNames (found) == juce::StringArray ("Audio/Old take.wav"));
}

TEST_CASE ("Clean Up offers nothing while the Versions folder holds a pack the store can't read: held, or damaged")
{
    TestSong s;
    s.addTrack ("Audio");
    keepVersion (s.context, "Before");
    writeSound (s.getProject().getAudioFolder().getChildFile ("Old take.wav"), 0.5);
    REQUIRE (waitForVersionHistory (s.context));
    CHECK (getNames (lookForUnused (s.context)) == juce::StringArray ("Audio/Old take.wav"));
    const auto pieces = s.getProject().getFolder().getChildFile ("Versions").getChildFile ("pieces");

    SUBCASE ("Another computer's pack, held by another program as the store reads it")
    {
        const auto before = pieces.findChildFiles (juce::File::findFiles, false, "*.pack");

        {
            phazite::VersionStore other (s.getProject().getFolder().getChildFile ("Versions"), "computer-b");
            auto song = phazite::test::copyWholeSong (*phazite::findSong (s.context));
            song.setProperty ("madeOnB", true, nullptr);
            REQUIRE (other.writeSong (phazite::splitSong (song)));
            other.getPieces().closeFiles();
        }

        auto packs = pieces.findChildFiles (juce::File::findFiles, false, "*.pack");
        packs.removeValuesIn (before);
        REQUIRE (packs.size() == 1);
        const HeldFile held (packs[0]);

        if (held.works())
        {
            const auto found = lookForUnused (s.context);
            CHECK (found.files.empty());
            CHECK_FALSE (found.unreadable.isEmpty());
        }
    }

    SUBCASE ("A pack whose trailer is damaged")
    {
        REQUIRE (
            pieces.getChildFile (juce::String::repeatedString ("0", 64) + ".pack").replaceWithText ("PZPK and nothing a pack ends with"));
        const auto found = lookForUnused (s.context);
        CHECK (found.files.empty());
        CHECK_FALSE (found.unreadable.isEmpty());
    }
}

TEST_CASE ("Clean Up reads nothing of the versions on the message thread, however many snapshots Local History keeps")
{
    // The review of known bug 129: the window and Delete read every kept song on the message thread.
    TestSong s;
    const auto track = s.addTrack ("Audio");
    keepVersion (s.context, "Before");
    auto* history = phazite::getVersionHistory (s.context);

    for (int i = 0; i < 8; ++i)
    {
        s.setVolume (track, -1.0f - (float) i);
        REQUIRE (dispatchMessagesUntil ([&s] { return phazite::countChanges (withChangesIn (s.context)) > 0; }));
        history->takeSnapshot ("auto");
        REQUIRE (waitForVersionHistory (s.context));
    }

    REQUIRE (phazite::getSnapshots (s.context).size() == 8);
    writeSound (s.getProject().getAudioFolder().getChildFile ("Old take.wav"), 0.5);
    const auto before = phazite::VersionStore::countSongsRead();

    phazite::ui::CleanUpPanel panel (s.context, phazite::Removal::outright);
    TestWindow window (panel, phazite::ui::CleanUpPanel::width, phazite::ui::CleanUpPanel::height);
    phazite::test::checkButtonIntents (panel, "the Clean Up window");
    REQUIRE (dispatchMessagesUntil ([&panel] { return ! panel.isLooking(); }));
    REQUIRE (panel.getNumFiles() == 1);
    Mouse buttons (panel);
    buttons.click (panel.getDeleteButton().getBounds().getCentre());
    REQUIRE (dispatchMessagesUntil ([&panel] { return ! panel.isDeleting() && ! panel.isLooking(); }));
    CHECK (panel.getSummary().startsWith ("Deleted 1 file."));

    const auto after = phazite::VersionStore::countSongsRead();
    INFO ("Songs read: " << (after.all - before.all) << ", on the message thread " << (after.onMessageThread - before.onMessageThread));
    CHECK (after.onMessageThread == before.onMessageThread);
    CHECK (after.all > before.all);
}

TEST_CASE ("Clean Up waits while a snapshot is written, saying why")
{
    // The review of known bug 61: a snapshot names files the Versions folder doesn't hold until it is written.
    TestSong s;
    const auto track = s.addTrack ("Audio");
    keepVersion (s.context, "Before");
    REQUIRE (phazite::canCleanUpAudio (s.context));
    s.setVolume (track, -6.0f);
    REQUIRE (dispatchMessagesUntil ([&s] { return phazite::countChanges (withChangesIn (s.context)) > 0; }));

    phazite::VersionHistory::holdWritesForTests = true;
    phazite::getVersionHistory (s.context)->takeSnapshot ("auto");
    CHECK_FALSE (phazite::canCleanUpAudio (s.context));
    CHECK (phazite::getWhyNotCleanUpAudio (s.context).contains ("being written"));
    phazite::VersionHistory::holdWritesForTests = false;
    REQUIRE (waitForVersionHistory (s.context));
    CHECK (phazite::canCleanUpAudio (s.context));
}

TEST_CASE ("The Clean Up window lists the files ticked, a click keeps one, and Delete deletes the others and says so")
{
    Files p;
    phazite::ui::CleanUpPanel panel (p.s.context, phazite::Removal::outright);
    TestWindow window (panel, phazite::ui::CleanUpPanel::width, phazite::ui::CleanUpPanel::height);
    CHECK (panel.getSummary().startsWith ("Looking for the audio files"));
    REQUIRE (dispatchMessagesUntil ([&panel] { return ! panel.isLooking(); })); // in the background
    REQUIRE (panel.getNumFiles() == 2);
    CHECK (panel.describeFile (0).startsWith ("Audio/Old take.wav, "));
    CHECK (panel.describeFile (0).endsWith (", to delete"));
    CHECK (panel.getSummary().startsWith ("2 of 2 ticked"));

    // A click on the second keeps it.
    auto& list = panel.getList();
    Mouse mouse (list);
    mouse.click (list.getRowPosition (1, true).getCentre());
    dispatchPendingMessages();
    CHECK_FALSE (panel.isTicked (1));
    CHECK (panel.describeFile (1).endsWith (", kept"));
    CHECK (panel.getSummary().startsWith ("1 of 2 ticked"));

    Mouse buttons (panel);
    buttons.click (panel.getDeleteButton().getBounds().getCentre());
    dispatchPendingMessages();
    REQUIRE (dispatchMessagesUntil ([&panel] { return ! panel.isDeleting() && ! panel.isLooking(); }));
    CHECK (panel.getSummary().startsWith ("Deleted 1 file."));
    CHECK (panel.getNumFiles() == 1);
    CHECK (panel.describeFile (0).startsWith ("Generated/Leftover.wav"));
    CHECK (panel.getCancelButton().getButtonText() == "Close");
    CHECK_FALSE (p.s.getProject().getAudioFolder().getChildFile ("Old take.wav").existsAsFile());
}

TEST_CASE ("Clean Up's Delete works on a thread of its own, the window held, and keeps a file the song came to play since the look")
{
    // The audit of 2026-11-20: Delete parsed the project file, its autosave and every backup again, then moved each file to the
    // recycle bin, all on the message thread: seconds, with no progress, for a large song with many backups or many takes.
    TestSong s;
    const auto track = s.addTrack ("Audio");
    auto& project = s.getProject();

    for (int i = 0; i < 8; ++i)
    {
        s.setVolume (track, -1.0f - (float) i);
        REQUIRE (project.save().wasOk()); // a backup each
    }

    juce::Array<juce::File> takes;

    for (int i = 0; i < 6; ++i)
        takes.add (writeSound (project.getAudioFolder().getChildFile ("Take " + juce::String (i + 1) + ".wav"), 0.2));

    REQUIRE (waitForVersionHistory (s.context));
    REQUIRE (project.getFolder().getChildFile ("Backups").getNumberOfChildFiles (juce::File::findFiles) > 1);
    phazite::ui::CleanUpPanel panel (s.context, phazite::Removal::outright);
    TestWindow window (panel, phazite::ui::CleanUpPanel::width, phazite::ui::CleanUpPanel::height);
    REQUIRE (dispatchMessagesUntil ([&panel] { return ! panel.isLooking(); }));
    REQUIRE (panel.getNumFiles() == 6);

    // The song plays one of them after the look.
    s.addAudioClip (track, takes[2], 0.0);

    // Each file's deletion held, as a recycle bin's move that takes long.
    struct Held
    {
        std::atomic<int> reached { 0 };
        std::atomic<bool> going { false }, onMessageThread { false };
    };

    const auto held = std::make_shared<Held>();
    phazite::UnusedAudioFinder::beforeDeletingForTests = [held] (const juce::File&)
    {
        if (juce::MessageManager::existsAndIsCurrentThread())
            held->onMessageThread = true;

        ++held->reached;
        const auto since = juce::Time::getMillisecondCounterHiRes();

        // Until let go; on the message thread the test can't let go, and it goes on at the limit, which fails the test.
        while (! held->going.load() && juce::Time::getMillisecondCounterHiRes() - since < hangTimeout)
            juce::Thread::sleep (1);
    };

    const juce::ScopeGuard letGo { [held]
                                   {
                                       held->going = true;
                                       phazite::UnusedAudioFinder::beforeDeletingForTests = nullptr;
                                   } };

    const auto savedReadBefore = phazite::UnusedAudioFinder::countSavedFilesRead();
    Mouse buttons (panel);
    buttons.click (panel.getDeleteButton().getBounds().getCentre());

    // The message thread is free while the first file's deletion is held: the window held, saying so.
    REQUIRE (dispatchMessagesUntil ([held] { return held->reached.load() == 1; }));
    CHECK_FALSE (held->onMessageThread.load());
    CHECK (panel.isDeleting());
    CHECK (s.context.isHoldingForWork());
    CHECK (panel.getSummary().startsWith ("Deleting 6 files"));
    CHECK_FALSE (panel.getDeleteButton().isEnabled());

    held->going = true;
    REQUIRE (dispatchMessagesUntil ([&panel] { return ! panel.isDeleting() && ! panel.isLooking(); }));
    CHECK_FALSE (held->onMessageThread.load());
    CHECK_FALSE (s.context.isHoldingForWork());
    CHECK (panel.getSummary().startsWith ("Deleted 5 files."));
    CHECK (takes[2].existsAsFile());

    for (const auto& take : takes)
        if (take != takes[2])
            CHECK_FALSE (take.existsAsFile());

    // The saved files read at the look weren't parsed again, and none on the message thread.
    const auto savedReadAfter = phazite::UnusedAudioFinder::countSavedFilesRead();
    CHECK (savedReadAfter.onMessageThread == savedReadBefore.onMessageThread);
    CHECK (savedReadAfter.all == savedReadBefore.all);
}

TEST_CASE ("Clean Up's Delete stops between two files when it is cancelled, and says what went")
{
    TestSong s;
    s.addTrack ("Audio");
    s.saveWithPluginStates(); // a folder of its own
    REQUIRE (waitForVersionHistory (s.context));
    juce::Array<juce::File> takes;

    for (int i = 0; i < 3; ++i)
        takes.add (writeSound (s.getProject().getAudioFolder().getChildFile ("Take " + juce::String (i + 1) + ".wav"), 0.2));

    phazite::UnusedAudioFinder finder (s.context);
    finder.find();
    REQUIRE (dispatchMessagesUntil ([&finder] { return ! finder.isLooking() && finder.getFound().has_value(); }));
    REQUIRE (finder.getFound()->files.size() == 3);

    // The window's hold as the app's session gives it, whose cancel the test calls as the progress window's Cancel would.
    phazite::ProjectContext::Cancel cancel;
    s.context.setWorkHolder (
        [&cancel] (const juce::String&, phazite::ProjectContext::Cancel c, phazite::ProjectContext::Progress)
        {
            cancel = std::move (c);
            return std::make_unique<phazite::ProjectContext::WorkHold>();
        });

    const auto going = std::make_shared<std::atomic<bool>> (false);
    const auto reached = std::make_shared<std::atomic<int>> (0);
    phazite::UnusedAudioFinder::beforeDeletingForTests = [going, reached] (const juce::File&)
    {
        if (++*reached > 1)
            return;

        const auto since = juce::Time::getMillisecondCounterHiRes();

        while (! going->load() && juce::Time::getMillisecondCounterHiRes() - since < hangTimeout)
            juce::Thread::sleep (1);
    };

    const juce::ScopeGuard letGo { [going]
                                   {
                                       *going = true;
                                       phazite::UnusedAudioFinder::beforeDeletingForTests = nullptr;
                                   } };

    std::optional<phazite::UnusedAudioFinder::Deleted> deleted;
    finder.deleteUnused (s.context, { takes[0], takes[1], takes[2] }, phazite::Removal::outright,
                         [&deleted] (phazite::UnusedAudioFinder::Deleted result) { deleted = std::move (result); });
    REQUIRE (dispatchMessagesUntil ([reached] { return reached->load() == 1; }));
    REQUIRE (cancel != nullptr);
    cancel ({});
    *going = true;
    REQUIRE (dispatchMessagesUntil ([&deleted] { return deleted.has_value(); }));
    CHECK (deleted->count == 1); // the file under way as it was cancelled
    CHECK (deleted->refused == "Stopped.");
    CHECK (reached->load() == 1);
    CHECK_FALSE (s.context.isHoldingForWork());
    CHECK_FALSE (takes[0].existsAsFile());
    CHECK (takes[1].existsAsFile());
    CHECK (takes[2].existsAsFile());
    s.context.setWorkHolder (nullptr);
}

namespace
{
// An audio file's work (an import's copy, say) held in its read until let go.
struct HeldAudioJob final : phazite::AudioWork::Job
{
    explicit HeldAudioJob (std::shared_ptr<std::atomic<bool>> going)
        : letGo (std::move (going))
    {
    }

    juce::String getTitle() const override { return "Importing Take.wav"; }

    void read (const phazite::BackgroundJobs::ShouldStop& shouldStop, std::atomic<float>&) override
    {
        while (! letGo->load() && ! shouldStop())
            juce::Thread::sleep (1);
    }

    void finish (phazite::ProjectContext&) override {}

    const std::shared_ptr<std::atomic<bool>> letGo;
};
} // namespace

TEST_CASE ("Clean Up neither looks nor deletes while an audio file's work is under way, and looks again once it can")
{
    // The audit's review, 2026-11-20: an import's copy is in the Audio folder before a clip plays it, so a look offered it,
    // and a delete, now behind the window's hold, could delete it under the clip the import's end then made.
    TestSong s;
    s.addTrack ("Audio");
    s.saveWithPluginStates(); // a folder of its own
    REQUIRE (waitForVersionHistory (s.context));
    const auto take = writeSound (s.getProject().getAudioFolder().getChildFile ("Take.wav"), 0.5);

    phazite::UnusedAudioFinder finder (s.context);
    finder.find();
    REQUIRE (dispatchMessagesUntil ([&finder] { return ! finder.isLooking() && finder.getFound().has_value(); }));
    REQUIRE (finder.getFound()->files.size() == 1);

    const auto going = std::make_shared<std::atomic<bool>> (false);
    const juce::ScopeGuard letGo { [going] { *going = true; } };
    phazite::getAudioWork (s.context).add (std::make_unique<HeldAudioJob> (going));
    CHECK_FALSE (phazite::canCleanUpAudio (s.context));
    CHECK (phazite::getWhyNotCleanUpAudio (s.context).contains ("imported"));

    // Delete refused at once, saying why; the take kept.
    std::optional<phazite::UnusedAudioFinder::Deleted> deleted;
    finder.deleteUnused (s.context, { take }, phazite::Removal::outright,
                         [&deleted] (phazite::UnusedAudioFinder::Deleted result) { deleted = std::move (result); });
    REQUIRE (deleted.has_value());
    CHECK (deleted->count == 0);
    CHECK (deleted->refused.contains ("imported"));
    CHECK (take.existsAsFile());

    // A look refused too, and wanted again once the work is over.
    finder.find();
    CHECK_FALSE (finder.isLooking());
    CHECK_FALSE (finder.shouldLookAgain());
    *going = true;
    waitForAudioWork (s.context);
    CHECK (finder.shouldLookAgain());
    finder.find();
    REQUIRE (dispatchMessagesUntil ([&finder] { return ! finder.isLooking() && finder.getFound().has_value(); }));
    CHECK_FALSE (finder.shouldLookAgain());
    CHECK (getNames (*finder.getFound()) == juce::StringArray ("Audio/Take.wav"));
}

TEST_CASE ("Clean Up never offers an instrument's recordings, which its SFZ file names")
{
    // An instrument put in the Audio folder by hand: its recordings are named by its SFZ file, which no clip or device
    // names as audio (model/devices/internal/SamplerInstruments.h), in its tree up to two folders above it.
    TestSong s;
    s.saveWithPluginStates(); // a folder of its own
    REQUIRE (waitForVersionHistory (s.context));
    const auto audio = s.getProject().getAudioFolder();
    writeSound (audio.getChildFile ("Piano/Samples/C4.wav"), 0.2);
    writeSound (audio.getChildFile ("Piano/Programs/Shared/C5.wav"), 0.2);
    REQUIRE (audio.getChildFile ("Piano/Programs/Grand.sfz").replaceWithText ("<region> sample=../Samples/C4.wav\n"));
    writeSound (audio.getChildFile ("Old take.wav"), 0.2);

    CHECK (getNames (lookForUnused (s.context)) == juce::StringArray ("Audio/Old take.wav"));
}

TEST_CASE ("An SFZ file put straight into the Audio folder shields the recordings it names, and only those")
{
    // Its tree would be the whole Audio folder: what it doesn't name, and what lies beside its recordings, is still offered.
    TestSong s;
    s.saveWithPluginStates();
    REQUIRE (waitForVersionHistory (s.context));
    const auto audio = s.getProject().getAudioFolder();
    writeSound (audio.getChildFile ("Samples/C4.wav"), 0.2);
    writeSound (audio.getChildFile ("Samples/Spare.wav"), 0.2);
    writeSound (audio.getChildFile ("Kit/kick.wav"), 0.2);
    REQUIRE (audio.getChildFile ("Grand.sfz").replaceWithText ("<region> sample=Samples/C4.wav\n"));
    REQUIRE (audio.getChildFile ("Kit/Kit.sfz").replaceWithText ("<region> sample=kick.wav\n"));
    writeSound (audio.getChildFile ("Old take.wav"), 0.2);

    CHECK (getNames (lookForUnused (s.context)) == juce::StringArray ("Audio/Old take.wav", "Audio/Samples/Spare.wav"));
}

namespace
{
// A project opened again from its file as another path spells it (through a link, by its short name; as a symbolic link to
// the home folder would): it opens where the file system spells it (model/base/RealPath.h), as an instrument's recordings
// are found by its load's rule (where its links lead, by long names), so that Clean Up compares them in one spelling. Its
// SFZ files straight in Audio, and in a folder of Audio's, naming one recording.
void checkSpeltOtherwise (TestSong& s, const juce::File& sameFile)
{
    s.reopenFrom (sameFile);
    REQUIRE (waitForVersionHistory (s.context));
    const auto audio = s.getProject().getAudioFolder();
    REQUIRE (s.getProject().getFile() == phazite::getRealPath (sameFile));
    REQUIRE (audio.isAChildOf (phazite::getRealPath (sameFile).getParentDirectory()));
    writeSound (audio.getChildFile ("Samples/C4.wav"), 0.2);
    REQUIRE (audio.getChildFile ("Grand.sfz").replaceWithText ("<region> sample=Samples/C4.wav\n"));
    REQUIRE (audio.getChildFile ("Kit").createDirectory());
    REQUIRE (audio.getChildFile ("Kit/Kit.sfz").replaceWithText ("<region> sample=../Samples/C4.wav\n"));
    writeSound (audio.getChildFile ("Old take.wav"), 0.2);

    CHECK (getNames (lookForUnused (s.context)) == juce::StringArray ("Audio/Old take.wav"));
}
} // namespace

TEST_CASE ("An SFZ file straight in the Audio folder of a project opened through a link shields the recordings it names")
{
    TemporaryFolder links; // gone after the project
    TestSong s;
    s.saveWithPluginStates();
    REQUIRE (waitForVersionHistory (s.context));
    const auto real = s.getProject().getFile();
    const auto link = links.folder.getChildFile ("Linked");

    if (! linkFolder (link, real.getParentDirectory()))
    {
        MESSAGE ("No link could be made here: nothing to spell otherwise.");
        return;
    }

    checkSpeltOtherwise (s, link.getChildFile (real.getFileName()));
}

#if JUCE_WINDOWS
TEST_CASE ("An SFZ file straight in the Audio folder of a project opened by its short 8.3 name shields the recordings it names")
{
    // As GitHub's Windows runners spell their temporary folder (C:\Users\RUNNER~1\...), where the volume makes short names.
    TestSong s;
    s.saveWithPluginStates();
    REQUIRE (waitForVersionHistory (s.context));
    const auto real = s.getProject().getFile();
    const auto longName = real.getFullPathName();
    const auto* longPath = longName.toWideCharPointer();
    std::wstring shortPath (GetShortPathNameW (longPath, nullptr, 0), L'\0');

    if (shortPath.empty() || GetShortPathNameW (longPath, shortPath.data(), (DWORD) shortPath.size()) == 0)
    {
        MESSAGE ("No short name could be asked for here.");
        return;
    }

    const juce::File shortFile (juce::String (shortPath.c_str()));

    if (shortFile.getFullPathName() == real.getFullPathName())
    {
        MESSAGE ("This volume makes no short names: nothing to spell otherwise.");
        return;
    }

    checkSpeltOtherwise (s, shortFile);
}
#endif

TEST_CASE ("Clean Up neither offers nor walks a link inside the Audio folder, where a sound the song plays shows under another name")
{
    // Known bug 272: the Audio folder was listed through the links in it, while what the song plays is known by one path, so
    // a sound the song plays was offered under the link's name, and deleting it deleted the sound in use. Audio/Link, a
    // junction (a symbolic link elsewhere), leads to Audio/Samples, which holds a sound a clip plays.
    TestSong s;
    const auto samples = s.getProject().getAudioFolder().getChildFile ("Samples");
    const auto sound = writeSound (samples.getChildFile ("C4.wav"), 0.5);
    s.addAudioClip (s.firstTrack, sound, 0.0);
    REQUIRE (getNames (lookForUnused (s.context)).isEmpty()); // played where it is

    if (! linkFolder (s.getProject().getAudioFolder().getChildFile ("Link"), samples))
    {
        MESSAGE ("Skipped: no link could be made to another folder here.");
        return;
    }

    REQUIRE (s.getProject().getAudioFolder().getChildFile ("Link/C4.wav").existsAsFile());
    CHECK (getNames (lookForUnused (s.context)).isEmpty());
    CHECK (sound.existsAsFile());
}

TEST_CASE ("Clean Up never offers a sound the song plays through a link inside the Audio folder, found where the link leads")
{
    // Known bug 272, the other way: a clip names its file through Audio/Link, a junction (a symbolic link elsewhere) to
    // Audio/Samples, which the look walks, finding the same file there under its real path. The two paths are compared as
    // the file each leads to.
    TestSong s;
    const auto samples = s.getProject().getAudioFolder().getChildFile ("Samples");
    const auto sound = writeSound (samples.getChildFile ("C4.wav"), 0.5);
    const auto unused = writeSound (samples.getChildFile ("D4.wav"), 0.5);

    if (! linkFolder (s.getProject().getAudioFolder().getChildFile ("Link"), samples))
    {
        MESSAGE ("Skipped: no link could be made to another folder here.");
        return;
    }

    const auto throughLink = s.getProject().getAudioFolder().getChildFile ("Link/C4.wav");
    REQUIRE (throughLink.existsAsFile());
    s.addAudioClip (s.firstTrack, throughLink, 0.0);
    REQUIRE (phazite::findAudioFilePaths (*phazite::findSong (s.context)).joinIntoString ("|").contains ("Link"));

    CHECK (getNames (lookForUnused (s.context)) == juce::StringArray ("Audio/Samples/D4.wav"));
    CHECK (sound.existsAsFile());
    CHECK (unused.existsAsFile());
}
