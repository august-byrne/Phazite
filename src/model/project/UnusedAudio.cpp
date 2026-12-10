// SPDX-License-Identifier: AGPL-3.0-or-later
#include "UnusedAudio.h"
#include "internal/Project.h"
#include "internal/ProjectContext.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/AudioWork.h"
#include "model/arrangement/internal/Import.h"
#include "model/base/RealPath.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/XmlReader.h"
#include "model/devices/internal/SamplerInstruments.h"
#include "model/transport/internal/Recording.h"
#include "model/versions/internal/VersionHistory.h"

#include <PhaziteText/model-project.h>
#include <PhaziteText/model-versions.h>
#include <algorithm>
#include <atomic>
#include <juce_events/juce_events.h>
#include <map>
#include <memory>
#include <set>

namespace phazite
{
namespace words = ::phazite::text::model::project;
namespace historyWords = ::phazite::text::model::versions::history;

// A deletion under way (UnusedAudioFinder::deleteUnused()): whether it was cancelled, how far it is, set on the finder's
// thread and read at the progress window's ticks; and, on the message thread, the window's hold and what it tells once done.
struct UnusedAudioFinder::Deletion
{
    std::atomic<bool> cancelled { false };
    std::atomic<float> progress { 0.0f };
    std::unique_ptr<ProjectContext::WorkHold> hold;
    std::function<void (Deleted)> done;
    juce::String why; // why it was cancelled, where a quit said
};

// What a look for the unused audio needs, taken on the message thread, and what it reads of the project's saved files, by
// their paths, while they stay as they were: so that a look can run on any thread.
struct UnusedAudioLook
{
    juce::File projectFile;
    juce::StringArray songPaths;                   // what the song plays now
    VersionHistory::AudioPathsFinder versionPaths; // what its versions play (VersionHistory.h), none for none
    int projectNumber = 0;

    struct Saved
    {
        juce::int64 size = 0, modified = 0;
        juce::StringArray paths;
    };

    std::map<juce::File, Saved> saved;
};

namespace
{
    std::atomic<int> savedFilesRead { 0 }, savedFilesReadOnMessageThread { 0 };

    // A path as a song holds it (WholeFile.h: readSongPath()): within the project's folder, from the home folder, or full.
    juce::File resolve (const juce::File& projectFolder, const juce::String& path)
    {
        return readSongPath (path, projectFolder);
    }

    // The songs the project's files on the disk hold: the project file as saved, its autosave and its backups, which closing
    // without saving, restoring the autosave or opening a backup brings back. Each a small file, read whole.
    juce::Array<juce::File> findSavedSongFiles (const juce::File& projectFile)
    {
        juce::Array<juce::File> files { projectFile, Project::getAutosaveFile (projectFile) };
        files.addArray (projectFile.getSiblingFile ("Backups").findChildFiles (juce::File::findFiles, false,
                                                                               juce::String ("*") + Project::fileExtension));
        return files;
    }

    // What the song plays: its clips read by their IDs (AudioClips.h).
    juce::StringArray findSongPaths (const ProjectContext& context)
    {
        return findAudioFilePaths (*findSong (context));
    }

    // What the saved files play, each read again only once it changed since the last look; what is kept of one gone since
    // (a backup thinned away) forgotten. False where it was told to stop first, between two files: a look under way as its
    // project closes read every backup that had changed first, the window waiting for it.
    bool addSavedPaths (UnusedAudioLook& look, juce::StringArray& paths, const std::function<bool()>& shouldStop = nullptr)
    {
        const auto files = findSavedSongFiles (look.projectFile);
        std::erase_if (look.saved, [&files] (const auto& entry) { return ! files.contains (entry.first); });

        for (const auto& file : files)
        {
            if (shouldStop != nullptr && shouldStop())
                return false;

            if (! file.existsAsFile())
                continue;

            const auto size = file.getSize();
            const auto modified = file.getLastModificationTime().toMilliseconds();
            auto& saved = look.saved[file];

            if (saved.size != size || saved.modified != modified)
            {
                ++savedFilesRead;

                if (juce::MessageManager::existsAndIsCurrentThread())
                    ++savedFilesReadOnMessageThread;

                // Read by Phazite's reader of XML (XmlReader.h), the paths its elements name looked for in what it read.
                auto bytes = std::make_shared<juce::MemoryBlock>();
                const auto read = file.loadFileAsData (*bytes) ? xml::read (std::move (bytes), schema::getNameTable()) : xml::Read();
                const auto readWhole = read.problem == xml::Problem::none && ! read.document.isEmpty();
                saved = { size, modified, readWhole ? findAudioFilePaths (NodeView::root (read.document)) : juce::StringArray() };
            }

            paths.addArray (saved.paths);
        }

        return true;
    }

    // The files the paths name, each by its real path (getRealPath(): every link on the way to a file followed, so that a
    // clip naming its file through a link in the Audio folder, which the walk below doesn't go through, compares equal with
    // the file where the link leads, Audio/Link/C4.wav with Audio/Samples/C4.wav; known bug 272).
    std::set<juce::File> resolveAll (const juce::File& projectFile, const juce::StringArray& paths)
    {
        std::set<juce::File> used;

        for (const auto& path : paths)
            used.insert (getRealPath (resolve (projectFile.getParentDirectory(), path)));

        return used;
    }

    // The files in a folder and its folders, as deep as they go, walked here rather than by JUCE's recursive listing, which
    // follows links, and its listing without them, which on Windows doesn't go into a folder the cloud keeps either (JUCE
    // workaround W35, docs/juce-workarounds.md). Never through a link (a junction or a symbolic link: isLinkElsewhere()),
    // which leads out of the folder, or to another of its own folders, where a file the song plays shows under another name
    // that it doesn't play (known bug 272): a link is left out, a link to a file too, and what it leads to is found only by
    // its own path, if the walk reaches it (and is compared with what the song plays by its real path: getRealPath()). False
    // if told to stop between two entries.
    bool addFilesWithin (const juce::File& folder, juce::Array<juce::File>& files, const std::function<bool()>& shouldStop)
    {
        std::vector<juce::File> folders { folder };

        while (! folders.empty())
        {
            const auto visiting = folders.back();
            folders.pop_back();

            for (const auto& entry : juce::RangedDirectoryIterator (visiting, false, "*", juce::File::findFilesAndDirectories))
            {
                if (shouldStop != nullptr && shouldStop())
                    return false;

                const auto file = entry.getFile();

                if (file.isSymbolicLink() && isLinkElsewhere (file, true, file.getLinkedTarget()))
                    continue;

                if (entry.isDirectory())
                    folders.push_back (file);
                else
                    files.add (file);
            }
        }

        return true;
    }

    // A look, on any thread: none where it was told to stop first.
    std::optional<UnusedAudio> look (UnusedAudioLook& look, const std::function<bool()>& shouldStop)
    {
        UnusedAudio found;
        found.projectNumber = look.projectNumber;
        auto paths = look.songPaths;

        if (look.versionPaths != nullptr)
        {
            auto versions = look.versionPaths (shouldStop);

            if (versions.stopped)
                return std::nullopt;

            found.unreadable = versions.unreadable;
            found.versionPaths = versions.paths;
            found.versionsKey = versions.key;
            paths.addArray (versions.paths);
        }

        // What a version that can't be read whole plays is unknown: nothing is offered.
        if (! found.unreadable.isEmpty())
            return found;

        if (! addSavedPaths (look, paths, shouldStop))
            return std::nullopt;

        const auto used = resolveAll (look.projectFile, paths);
        const auto folder = look.projectFile.getParentDirectory();
        juce::Array<juce::File> files;

        // The folders' files one at a time, so that it stops between two of them, and none through a link.
        for (const auto* subfolder : { "Audio", "Generated" }) // not user text: folders' names
            if (! addFilesWithin (folder.getChildFile (subfolder), files, shouldStop))
                return std::nullopt;

        // An instrument's recordings are no project's audio, which a sampler names through the instrument alone
        // (SamplerInstruments.h): never offered. Those its SFZ file names, found as its load finds them; and, for one in a
        // folder of its own, its tree (its folder and the two above it, within the folder looked in), where an instrument
        // keeps what its text doesn't name (another program's recordings). One straight in Audio or Generated shields only what
        // it names: its tree would be the whole folder. One whose text can't be read there shields that folder, what it names
        // being unknown.
        juce::Array<juce::File> instrumentTrees;
        std::set<juce::File> recordings;

        for (const auto& file : files)
        {
            if (getFileKind (file) != FileKind::instrument)
                continue;

            const auto scanned =
                file.isAChildOf (folder.getChildFile ("Audio")) ? folder.getChildFile ("Audio") : folder.getChildFile ("Generated");
            auto tree = file.getParentDirectory();

            for (int up = 0; up < 2 && tree.getParentDirectory().isAChildOf (scanned); ++up)
                tree = tree.getParentDirectory();

            const auto named = findInstrumentRecordings (file, shouldStop);

            if (shouldStop != nullptr && shouldStop())
                return std::nullopt;

            if (named.has_value())
                recordings.insert (named->begin(), named->end());

            if (tree != scanned || ! named.has_value())
                instrumentTrees.addIfNotAlreadyThere (tree);
        }

        const auto isInInstrument = [&instrumentTrees, &recordings] (const juce::File& file)
        {
            return recordings.count (file) > 0
                   || std::any_of (instrumentTrees.begin(), instrumentTrees.end(),
                                   [&file] (const juce::File& tree) { return file.isAChildOf (tree); });
        };

        for (const auto& file : files)
            if (getFileKind (file) == FileKind::audio && used.count (getRealPath (file)) == 0 && ! isInInstrument (file))
                found.files.push_back ({ file, file.getRelativePathFrom (folder).replaceCharacter ('\\', '/'), file.getSize() });

        std::sort (found.files.begin(), found.files.end(),
                   [] (const auto& a, const auto& b) { return a.name.compareNatural (b.name) < 0; });
        return found;
    }
} // namespace

juce::String getWhyNotCleanUpAudio (const ProjectContext& context)
{
    const auto* song = findSong (context);
    const auto* history = getVersionHistory (context);

    if (song == nullptr || song->getFile() == juce::File())
        return words::cleanUp::needsFolder;

    if (isRecording (*song))
        return words::cleanUp::notWhileRecording;

    // An import's copy, or a sound's, is written into the Audio folder before a clip or a device plays it: it would be offered,
    // and deleted under the clip its work then makes.
    if (getAudioWork (context).isBusy())
        return words::cleanUp::notWhileImporting;

    // An old version open in its place: what the song plays is the version's, not its own (Clean Up's command goes back to
    // Now first).
    if (song->isShowingOther())
        return words::cleanUp::notWhileVersionOpen;

    if (history != nullptr && history->isReading())
        return historyWords::stillReading;

    if (history != nullptr && history->isWriting())
        return words::cleanUp::notWhileWriting;

    return {};
}

bool canCleanUpAudio (const ProjectContext& context)
{
    return getWhyNotCleanUpAudio (context).isEmpty();
}

//==============================================================================
UnusedAudioFinder::UnusedAudioFinder (const ProjectContext& c)
    : context (c),
      jobs ("Phazite unused audio", 1, juce::Thread::Priority::low), // not user text: a thread's name
      saved (std::make_shared<UnusedAudioLook>())
{
}

UnusedAudioFinder::~UnusedAudioFinder()
{
    jobs.removeAll (true); // a look or a deletion under way stops at its next step (a deletion's: its next file)

    if (deleting != nullptr)
        deleting->hold = nullptr; // whose cancel holds the deletion
}

UnusedAudioFinder::SavedFilesRead UnusedAudioFinder::countSavedFilesRead() noexcept
{
    return { savedFilesRead.load(), savedFilesReadOnMessageThread.load() };
}

void UnusedAudioFinder::deleteUnused (ProjectContext& projectContext, const juce::Array<juce::File>& files, Removal removal,
                                      std::function<void (Deleted)> done)
{
    jassert (&projectContext == &context);

    const auto refuse = [&done] (const juce::String& why)
    {
        if (done != nullptr)
            done ({ 0, why });
    };

    if (deleting != nullptr || looking)
        return refuse (words::cleanUp::stillAtWork);

    if (! found.has_value())
        return refuse (words::cleanUp::notLookedYet);

    if (const auto why = getWhyNotCleanUpAudio (context); why.isNotEmpty())
        return refuse (why);

    if (found->projectNumber != context.getProjectNumber())
        return refuse (words::cleanUp::otherProject);

    if (! found->unreadable.isEmpty())
        return refuse (words::cleanUp::versionsUnreadable (found->unreadable.joinIntoString ("; ")));

    // The versions as they were at the look: anything that came since (a commit, a song left on a branch, a snapshot that
    // arrived from another computer) is looked at again first.
    if (const auto* history = getVersionHistory (context); history != nullptr && history->findVersionsAudioKey() != found->versionsKey)
        return refuse (words::cleanUp::versionsChanged);

    // What the song plays now, which the window's hold keeps as it is until the end (no command runs, nothing is dropped on
    // it, nothing records), and what the versions played at the look; the saved files are read on the finder's thread.
    auto paths = findSongPaths (context);
    paths.addArray (found->versionPaths);
    juce::Array<juce::File> toDelete;

    for (const auto& unused : found->files)
        if (files.contains (unused.file))
            toDelete.add (unused.file);

    auto deletion = std::make_shared<Deletion>();
    deletion->done = std::move (done);
    deleting = deletion;

    // Cancelled (the progress window's Cancel, Escape, a quit): stopped before the next file, what went staying gone (the
    // recycle bin keeps it); the hold let go of as its thread says so, a file's move later at most.
    deletion->hold = projectContext.holdForWork (
        words::cleanUp::deleting,
        [deletion] (const juce::String& why)
        {
            deletion->why = why.isNotEmpty() ? why : juce::String (words::cleanUp::stopped);
            deletion->cancelled = true;
        },
        [deletion] { return deletion->progress.load(); });

    const auto weak = juce::WeakReference<UnusedAudioFinder> (this);

    jobs.add (
        [deletion, weak, removal, paths = std::move (paths), toDelete = std::move (toDelete), projectFile = findSong (context)->getFile(),
         saved = saved, before = beforeDeletingForTests] (const BackgroundJobs::ShouldStop& shouldStop) mutable
        {
            const auto stop = [&shouldStop, &deletion] { return shouldStop() || deletion->cancelled.load(); };

            // What the saved files play, each read again only where it changed since a look read it (this thread's, one job at a
            // time).
            UnusedAudioLook again;
            again.projectFile = projectFile;
            again.saved = std::move (saved->saved);
            const auto read = addSavedPaths (again, paths, stop);
            saved->saved = std::move (again.saved);
            auto count = 0;

            if (read)
            {
                const auto used = resolveAll (projectFile, paths);

                for (int i = 0; i < toDelete.size() && ! stop(); ++i)
                {
                    const auto& file = toDelete.getReference (i);

                    if (before != nullptr)
                        before (file);

                    if (used.count (getRealPath (file)) == 0 && file.existsAsFile()
                        && (removal == Removal::toRecycleBin ? file.moveToTrash() : file.deleteFile()))
                        ++count;

                    deletion->progress = (float) (i + 1) / (float) toDelete.size();
                }
            }

            juce::MessageManager::callAsync (
                [weak, deletion, count]
                {
                    if (auto* self = weak.get())
                        self->deleted (deletion, { count, {} });
                });
        });
}

void UnusedAudioFinder::deleted (const std::shared_ptr<Deletion>& deletion, Deleted result)
{
    if (deleting != deletion)
        return;

    deleting = nullptr;
    ++deletionsEnded;
    auto done = std::move (deletion->done);
    deletion->hold = nullptr; // the window is its own again before done is told

    if (deletion->cancelled.load())
        result.refused = deletion->why; // set before cancelled, on this thread

    if (done != nullptr)
        done (result);
}

void UnusedAudioFinder::find()
{
    if (! canCleanUpAudio (context))
    {
        // Refused: looked for again once it can look (shouldLookAgain()). What another project's look found isn't this one's.
        lookAgain = false;
        refused = true;

        if (found.has_value() && found->projectNumber != context.getProjectNumber())
            found.reset();

        if (onFound != nullptr)
            onFound();

        return;
    }

    // One look at a time, the next once it is done.
    if (looking)
    {
        lookAgain = true;
        return;
    }

    looking = true;
    refused = false;
    UnusedAudioLook prepared;
    prepared.projectFile = findSong (context)->getFile();
    prepared.songPaths = findSongPaths (context);
    lookedFor = prepared.songPaths;
    prepared.projectNumber = context.getProjectNumber();

    if (const auto* history = getVersionHistory (context))
        prepared.versionPaths = history->makeAudioPathsFinder();

    jobs.add (
        [prepared = std::move (prepared), saved = saved,
         weak = juce::WeakReference<UnusedAudioFinder> (this)] (const BackgroundJobs::ShouldStop& shouldStop) mutable
        {
            // What was read of the saved files before, kept for the next look (one at a time, on this thread).
            prepared.saved = std::move (saved->saved);
            auto result = look (prepared, shouldStop);
            saved->saved = std::move (prepared.saved);

            if (! result.has_value())
                return; // told to stop: the finder goes

            juce::MessageManager::callAsync (
                [weak, result = std::move (*result)]() mutable
                {
                    if (auto* self = weak.get())
                        self->looked (std::move (result));
                });
        });
}

void UnusedAudioFinder::looked (UnusedAudio look)
{
    looking = false;

    // Not another project's, which opened meanwhile, nor one begun before the song changed what it plays (it would count a
    // file played now, located or imported meanwhile): looked for again.
    if (look.projectNumber == context.getProjectNumber() && findSong (context) != nullptr && findSongPaths (context) == lookedFor)
        found = std::move (look);
    else
        lookAgain = true;

    if (std::exchange (lookAgain, false))
        find();

    if (onFound != nullptr)
        onFound();
}
} // namespace phazite
