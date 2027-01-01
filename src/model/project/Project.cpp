// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Project.h"
#include "devices/core/Clock.h"
#include "devices/modulation/Modulators.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/BackgroundJobs.h"
#include "model/base/Json.h"
#include "model/base/KeptByAge.h"
#include "model/base/MainThread.h"
#include "model/base/Progress.h"
#include "model/base/RealPath.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/DeviceStoreValue.h"
#include "model/base/internal/Devices.h"
#include "model/base/internal/DevicesArea.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementTree.h"
#include "model/base/internal/ModulationValue.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SendsArea.h"
#include "model/base/internal/SendsValue.h"
#include "model/base/internal/SongHistory.h"
#include "model/base/internal/SongOwnArea.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/TrackSwitchesValue.h"
#include "model/base/internal/TracksArea.h"
#include "model/base/internal/TracksOutside.h"
#include "model/base/internal/TracksValue.h"
#include "model/base/internal/WholeState.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/InstrumentPaths.h"
#include "model/devices/internal/Parameters.h"
#include "model/engine/AppInfo.h"
#include "model/midi/internal/MidiLinks.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Freeze.h"
#include "model/mixer/internal/Mixer.h"
#include "model/mixer/internal/Sidechain.h"
#include "model/plugins/internal/LoadedPlugins.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteText/model-project.h>
#include <juce_cryptography/juce_cryptography.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::project;

bool isLinkElsewhere (const juce::File& entry, bool isSymbolicLink, const juce::File& linkedTarget)
{
    // A reparse point that leads to itself (a folder or a file the cloud keeps, on Windows) isn't a link. JUCE workaround
    // W35 (docs/juce-workarounds.md).
    return isSymbolicLink && linkedTarget != entry;
}

namespace
{
    // What a save writes that the song doesn't hold yet: its devices' states as they are now, outside the undo history
    // (Song::storeDeviceStates()), and its next ID past every ID it holds.
    void storeForSaving (Song& song)
    {
        song.storeDeviceStates();
        countIDs (song);
    }

    // Writes the song a state holds into a project file, its text written from the state as it is made, with no tree between
    // (model/base/internal/SongState.h: writeProjectText()), through a temporary file that takes its place once it is whole:
    // each property on a line of its own, in the order of their names, each value in the one text the song's versions write
    // it in too, so that a tool that compares text (git, say) shows a change as the lines it changed. A write that fails
    // leaves the file as it was, and says why (model/base/WholeFile.h).
    juce::Result writeProjectFile (const SongState& song, const juce::File& file)
    {
        juce::MemoryOutputStream text;
        writeProjectText (text, song);
        return writeWholeFile (file, text.getData(), text.getDataSize());
    }

    // The folder <parentFolder>/<name>, named as files can be, for a project of that name, or nothing, with error set, if
    // the name is empty or the folder exists.
    juce::File findNewProjectFolder (const juce::File& parentFolder, const juce::String& name, juce::String& error)
    {
        const auto safeName = makeUsableFileName (name.trim());

        if (safeName.isEmpty())
        {
            error = words::files::needsName;
            return {};
        }

        const auto folder = parentFolder.getChildFile (safeName);

        if (folder.exists())
        {
            error = words::files::folderThere (safeName, parentFolder.getFullPathName());
            return {};
        }

        return folder;
    }

    // That folder made, or nothing, with error set, if it can't be.
    juce::File makeProjectFolder (const juce::File& parentFolder, const juce::String& name, juce::String& error)
    {
        const auto folder = findNewProjectFolder (parentFolder, name, error);

        if (folder == juce::File())
            return {};

        if (const auto result = folder.createDirectory(); result.failed())
        {
            error = words::files::couldntCreateFolder (result.getErrorMessage());
            return {};
        }

        return folder;
    }

    //==============================================================================
    // What a copy of a project takes along: the files it plays and made, its frozen tracks' and renders' (Cache), and its
    // versions (model/versions/), if it keeps any: a copy of a project is a copy with its past. Its backups don't come, but
    // for what is there of takes that wait for the next opening (Project::setTakesLeft()).
    constexpr const char* foldersCopied[] = { "Audio", "Generated", "Renders", "Cache", "Versions" }; // not user text: folders' names

    // Those folders' folders and files, each file with its size and time of change as listed, and how many bytes the files
    // hold, listed before any is copied.
    struct ListedFile
    {
        juce::File file;
        juce::int64 size = 0;
        juce::Time modified;
        juce::String copiedAs {}; // its path in the copy, where that isn't the one it has in the project (getJournalInCopy())
    };

    struct FoldersToCopy
    {
        std::vector<juce::File> folders;
        std::vector<ListedFile> files;
        juce::int64 bytes = 0;
    };

    // A folder's folders and files, and theirs, walked here rather than by JUCE's recursive listing, which on Windows
    // doesn't go into a folder the cloud keeps (JUCE workaround W35, docs/juce-workarounds.md). Never through a link: a
    // project from someone else may hold one to anywhere (its home folder, or the project itself, a loop); a link to a folder
    // is left out with what it leads to, and a link to a file too.
    void listFolder (const juce::File& folder, FoldersToCopy& list)
    {
        for (const auto& entry : juce::RangedDirectoryIterator (folder, false, "*", juce::File::findFilesAndDirectories))
        {
            const auto file = entry.getFile();

            if (file.isSymbolicLink() && isLinkElsewhere (file, true, file.getLinkedTarget()))
                continue;

            if (entry.isDirectory())
            {
                list.folders.push_back (file);
                listFolder (file, list);
            }
            else
            {
                list.files.push_back ({ file, entry.getFileSize(), entry.getModificationTime() });
                list.bytes += entry.getFileSize();
            }
        }
    }

    // Which of those a list holds, for a copy that copies the versions last (copyVersions()): what its history writes, the
    // versions but their bounces; or all else, the bounces with it, which a render writes, each on a thread of its own
    // (mayLeaveBehind()), and which can be as large as the audio.
    enum class FoldersListed
    {
        versions,
        allButVersions
    };

    FoldersToCopy listFoldersToCopy (const juce::File& projectFolder, FoldersListed listed)
    {
        FoldersToCopy list;
        const auto versions = projectFolder.getChildFile ("Versions");
        const auto bounces = versions.getChildFile ("bounces");

        const auto add = [&list] (const juce::File& folder)
        {
            if (folder.isDirectory() && ! (folder.isSymbolicLink() && isLinkElsewhere (folder, true, folder.getLinkedTarget())))
            {
                list.folders.push_back (folder);
                listFolder (folder, list);
            }
        };

        for (const auto* name : foldersCopied)
        {
            const auto folder = projectFolder.getChildFile (name);

            if ((listed == FoldersListed::allButVersions) == (folder != versions))
                add (folder);
        }

        if (listed == FoldersListed::allButVersions)
            add (bounces);

        if (listed == FoldersListed::versions)
        {
            std::erase_if (list.folders, [&bounces] (const juce::File& each) { return each == bounces || each.isAChildOf (bounces); });
            std::erase_if (list.files,
                           [&] (const ListedFile& each)
                           {
                               const auto isBounce = each.file.isAChildOf (bounces);
                               list.bytes -= isBounce ? each.size : 0;
                               return isBounce;
                           });
        }

        return list;
    }

    // The path that a take's journal has in a copy of its project: the new project's own (Project::findTakeJournals()).
    juce::String getJournalInCopy (const juce::File& journal, const juce::File& projectFile, const juce::String& newName)
    {
        const auto afterName = journal.getFileName().substring (projectFile.getFileNameWithoutExtension().length());
        return "Backups/" + newName + afterName; // not user text: a folder's name
    }

    // Whether a file the copy couldn't copy may be left behind: a render of an audio clip in the Cache folder, which Phazite
    // renders again from the clip as it plays, or a commit's bounce in the versions' bounces folder, which Phazite bounces
    // again as it is asked for, that went or changed since it was listed (closing the project tidied it up, a clip rendered it
    // again, or a bounce was being written on a thread of its own); and a take's journal, whose take waits because another
    // program holds what is its own, which must not keep the user from saving. Nothing else: a frozen track's file there may
    // be all that is left of a plug-in this computer hasn't, so it is never left behind, and any other failure (a full disk, a
    // file another program holds longer than copyFile() tries) fails the copy.
    bool mayLeaveBehind (const ListedFile& listed, const juce::File& projectFolder)
    {
        if (listed.copiedAs.isNotEmpty())
            return true;

        const auto isRender =
            listed.file.isAChildOf (projectFolder.getChildFile ("Cache")) && listed.file.getFileName().startsWith (renderFilePrefix);
        const auto isBounce = listed.file.getParentDirectory() == projectFolder.getChildFile ("Versions").getChildFile ("bounces")
                              && listed.file.hasFileExtension (".flac");

        if (! isRender && ! isBounce)
            return false;

        return ! listed.file.existsAsFile() || listed.file.getSize() != listed.size
               || listed.file.getLastModificationTime() != listed.modified;
    }

    juce::int64 backupTime = 0; // Project::setBackupTime()'s; 0 for the computer's clock

    juce::int64 getBackupTime()
    {
        return backupTime != 0 ? backupTime : juce::Time::currentTimeMillis();
    }

    // One of a project's backups (backUpProjectFile(), below): when its version was saved, its modification time; and its
    // number among those of one second, 1 for the first.
    struct Backup
    {
        juce::File file;
        juce::int64 time = 0;
        int number = 1;
    };

    juce::String getBackupStem (const juce::File& projectFile, juce::Time saved)
    {
        return projectFile.getFileNameWithoutExtension() + " " + saved.formatted ("%Y-%m-%d %H-%M-%S");
    }

    // The number of a file named as the project's backups are ("<project> YYYY-MM-DD HH-MM-SS", then "_<n>" from 2), or 0
    // for one that isn't (another name's autosave, a temporary file a crash left, a file the user put there).
    int readBackupNumber (const juce::File& projectFile, const juce::File& candidate)
    {
        const auto prefix = projectFile.getFileNameWithoutExtension() + " ";
        const auto name = candidate.getFileNameWithoutExtension();

        if (! candidate.hasFileExtension (Project::fileExtension) || ! name.startsWith (prefix))
            return 0;

        const auto rest = name.substring (prefix.length());
        const juce::String stamp ("0000-00-00 00-00-00"); // a digit for each 0

        if (rest.length() < stamp.length())
            return 0;

        for (int i = 0; i < stamp.length(); ++i)
            if (stamp[i] == '0' ? ! juce::CharacterFunctions::isDigit (rest[i]) : rest[i] != stamp[i])
                return 0;

        const auto suffix = rest.substring (stamp.length());

        if (suffix.isEmpty())
            return 1;

        const auto digits = suffix.substring (1);

        if (! suffix.startsWithChar ('_') || digits.isEmpty() || digits.length() > 9 || ! digits.containsOnly ("0123456789")
            || digits.startsWithChar ('0'))
            return 0;

        return digits.getIntValue() >= 2 ? digits.getIntValue() : 0;
    }

    bool isOlder (const Backup& a, const Backup& b)
    {
        return a.time != b.time ? a.time < b.time : a.number < b.number;
    }

    // The project's backups, oldest first: by when their versions were saved, and of one second by their numbers.
    std::vector<Backup> findBackups (const juce::File& projectFile)
    {
        std::vector<Backup> found;

        for (const auto& candidate : projectFile.getSiblingFile ("Backups").findChildFiles (juce::File::findFiles, false,
                                                                                            juce::String ("*") + Project::fileExtension))
            if (const auto number = readBackupNumber (projectFile, candidate); number > 0)
                found.push_back ({ candidate, candidate.getLastModificationTime().toMilliseconds(), number });

        std::sort (found.begin(), found.end(), isOlder);
        return found;
    }

    // What came of a backup of the project file (backUpProjectFile()): none, the project having no file yet; the file kept
    // among the backups (copied, or held by the newest already); or a copy that failed.
    enum class BackupOutcome
    {
        none,
        kept,
        failed
    };

    // The project file into Backups/, as Project.h says (Project::BackgroundWriter::backUp()), on the writer's thread: the
    // comparison with the newest backup, the copy and the thinning by age, at `now` (Project::setBackupTime()'s clock, read on
    // the message thread as the backup was asked for). The copy is whole or not there (WholeFile.h: copyWholeFile(), which
    // also says a file that can't be read is none before it reads, and keeps the file's time of change); a file another
    // program holds a moment is tried again for a second or so.
    BackupOutcome backUpProjectFile (const juce::File& file, juce::int64 now)
    {
        if (! file.existsAsFile())
            return BackupOutcome::none;

        const auto backups = file.getSiblingFile ("Backups");
        backups.createDirectory();

        // The project's backups, oldest first (Project.h names them); nothing else there is one.
        auto versions = findBackups (file);

        // A file the newest backup holds already is no new backup (ten saves without a change make one), and its versions
        // are thinned as they are.
        if (versions.empty() || ! file.hasIdenticalContentTo (versions.back().file))
        {
            // Named, and dated, by when this version was saved.
            const auto saved = file.getLastModificationTime();
            const auto stem = getBackupStem (file, saved);
            auto copy = backups.getChildFile (stem + Project::fileExtension);
            int number = 1;

            while (copy.exists())
                copy = backups.getChildFile (stem + "_" + juce::String (++number) + Project::fileExtension);

            if (copyWholeFile (file, copy, nullptr).failed())
                return BackupOutcome::failed;

            versions.push_back ({ copy, saved.toMilliseconds(), number });
            std::sort (versions.begin(), versions.end(), isOlder); // newest, unless the computer's clock went back
        }

        // Kept by age, as Local History is, and the newest of those older than that too (Project.h). Oldest first, so that of
        // two of one time keepByAge() keeps the later one.
        std::vector<juce::int64> times;

        for (const auto& version : versions)
            times.push_back (version.time);

        auto keep = keepByAge (times, now);

        for (size_t i = versions.size(); i-- > 0;)
        {
            if (now - versions[i].time > keptByAge::dailyFor)
            {
                keep[i] = true; // newest first: the newest of them
                break;
            }
        }

        for (size_t i = 0; i < versions.size(); ++i)
            if (! keep[i])
                versions[i].file.deleteFile();

        return BackupOutcome::kept;
    }

    // The folders listed copied into another project's folder, which holds every folder a project has once it is done
    // (those it hadn't made empty). Any thread; whatever it leaves is the caller's to delete.
    juce::Result copyFolders (const juce::File& from, const juce::File& to, const FoldersToCopy& list,
                              const std::function<bool()>& shouldStop, std::atomic<juce::int64>& copied)
    {
        for (const auto& folder : list.folders)
            if (! to.getChildFile (folder.getRelativePathFrom (from)).createDirectory())
                return juce::Result::fail (words::files::couldntMakeCopyFolder (folder.getRelativePathFrom (from)));

        for (const auto& listed : list.files)
        {
            if (shouldStop())
                return juce::Result::fail (words::files::copyCancelled);

            const auto& file = listed.file;
            const auto target = to.getChildFile (listed.copiedAs.isNotEmpty() ? listed.copiedAs : file.getRelativePathFrom (from));

            // Each a piece at a time, a file another program holds a moment tried again; what it made of one it couldn't copy
            // deleted (WholeFile.h: copyWholeFile()).
            const auto copiedFile = copyWholeFile (file, target, shouldStop, &copied);

            if (copiedFile.wasOk())
                continue;

            if (shouldStop())
                return juce::Result::fail (words::files::copyCancelled);

            // A clip's render or a commit's bounce that went or changed while the copy ran is left behind, as if it hadn't been
            // made yet.
            if (mayLeaveBehind (listed, from))
                continue;

            return juce::Result::fail (
                words::files::couldntCopyFile (file.getRelativePathFrom (from).replaceCharacter ('\\', '/'), copiedFile.getErrorMessage()));
        }

        for (const auto* name : { "Audio", "Generated", "Renders", "Cache", "Backups" }) // not user text: folders' names
            if (! to.getChildFile (name).createDirectory())
                return juce::Result::fail (words::files::couldntMakeSubfolder (juce::String (name)));

        return juce::Result::ok();
    }

    // A first save's copy of the project's versions, last, listed as it starts: what their history writes is all written by
    // then (Project::VersionsCopier; known bug 169).
    juce::Result copyVersions (const juce::File& from, const juce::File& to, const std::function<bool()>& shouldStop,
                               std::atomic<juce::int64>& copied)
    {
        return copyFolders (from, to, listFoldersToCopy (from, FoldersListed::versions), shouldStop, copied);
    }

    // When this Phazite started: a copy marked before then was left by another run, which can't be writing it any more (one
    // Phazite runs at a time: PhaziteRunning, src/app/Main.cpp).
    const juce::Time processStart = juce::Time::getCurrentTime();

    // Whether a folder is a copy that a save that never finished left (a crash in the middle of one): named "(saving)", with
    // Phazite's marker in it, made before this run started, and holding no project file, so never a project the user named
    // so (whose marker a program held for a moment as it was made: putInPlace()). Nothing else is one: a folder without the
    // marker may be the user's.
    bool isLeftover (const juce::File& folder)
    {
        const auto marker = folder.getChildFile (Project::copyMarkerName);
        return folder.getFileName().contains (" (saving)") && folder.isDirectory() && ! folder.isSymbolicLink() && marker.existsAsFile()
               && marker.getLastModificationTime() < processStart
               && folder.findChildFiles (juce::File::findFiles, false, juce::String ("*") + Project::fileExtension).isEmpty();
    }

    // How a leftover copy is removed: null, by moving it to the system's trash (setLeftoverCopyRemoval()).
    std::function<bool (const juce::File&)> leftoverCopyRemoval;

    // The leftover copies in a folder moved to the system's trash, where the user can still get one back, on a background
    // thread: one can hold gigabytes of audio, on a network drive. But for the copy being made now, which it doesn't so
    // much as look at: on Windows a folder looked into can't be given its name meanwhile.
    void removeLeftoverCopies (const juce::File& parentFolder, const juce::File& beingMade, BackgroundJobs& jobs)
    {
        jobs.add (
            [parentFolder, beingMade, remove = leftoverCopyRemoval] (const BackgroundJobs::ShouldStop& shouldStop)
            {
                for (const auto& folder : parentFolder.findChildFiles (juce::File::findDirectories, false, "* (saving)*"))
                {
                    if (shouldStop() || folder == beingMade || ! isLeftover (folder))
                        continue;

                    if (remove != nullptr)
                        remove (folder);
                    else
                        folder.moveToTrash();
                }
            });
    }

    // Where the copy goes until it is whole, beside the folder it becomes: "<name> (saving)", with Phazite's marker in it, which
    // says that it is Phazite's to remove if it is ever left behind (removeLeftoverCopies()).
    juce::File makeCopyFolder (const juce::File& folder, BackgroundJobs& removals, juce::String& error)
    {
        const auto copy = folder.getParentDirectory().getNonexistentChildFile (folder.getFileName() + " (saving)", {}, true);
        removeLeftoverCopies (folder.getParentDirectory(), copy, removals);

        if (const auto result = copy.createDirectory(); result.failed())
        {
            error = words::files::couldntCreateFolder (result.getErrorMessage());
            return {};
        }

        if (! copy.getChildFile (Project::copyMarkerName).create())
        {
            copy.deleteRecursively();
            error = words::files::couldntWriteParent (folder.getParentDirectory().getFullPathName());
            return {};
        }

        return copy;
    }

    // The whole copy put in the folder's place; false if the folder was made meanwhile, or the copy couldn't move.
    juce::Result putInPlace (const juce::File& copy, const juce::File& folder)
    {
        if (folder.exists())
            return juce::Result::fail (words::files::folderThere (folder.getFileName(), folder.getParentDirectory().getFullPathName()));

        if (! copy.moveFileTo (folder))
            return juce::Result::fail (words::files::couldntNameFolder (folder.getFileName()));

        // A project's folder now, the user's: its marker goes, tried again while another program (an antivirus, the indexer)
        // holds it a moment. One that stays does no harm: a folder with a project file in it is never taken for a leftover.
        const auto marker = folder.getChildFile (Project::copyMarkerName);

        for (int attempt = 0; attempt < 5 && ! marker.deleteFile(); ++attempt)
            juce::Thread::sleep (20);

        return juce::Result::ok();
    }

} // namespace

bool isLeftoverCopy (const juce::File& folder)
{
    return isLeftover (folder);
}

void setLeftoverCopyRemoval (std::function<bool (const juce::File&)> removal)
{
    leftoverCopyRemoval = std::move (removal);
}

const std::vector<SwitchProperty>& getSwitchProperties()
{
    using namespace schema;

    // clang-format off
    static const std::vector<SwitchProperty> switches {
        { &PHAZITE,   &loopFollowsSong,        false, true },
        { &PHAZITE,   &loop,                   true,  false },
        { &PHAZITE,   &metronome,              true,  false },
        { &PHAZITE,   &patternsKeepTheirSpeed, true,  false },
        { &PHAZITE,   &punch,                  false, false },
        { &PHAZITE,   &gridSnap,               false, true },
        { &PHAZITE,   &gridAdaptive,           false, true },
        { &PHAZITE,   &gridTriplets,           false, false },
        { &PIANOROLL, &gridSnap,               false, true },
        { &PIANOROLL, &gridAdaptive,           false, true },
        { &PIANOROLL, &gridTriplets,           false, false },
        { &TRACK,     &trackMute,              true,  false },
        { &TRACK,     &trackSolo,              true,  false },
        { &TRACK,     &folderBus,              true,  false },
        { &TRACK,     &trackFrozen,            true,  false },
        { &TRACK,     &trackCollapsed,         false, false },
        { &TRACK,     &trackPinned,            false, false },
        { &TRACK,     &drumMode,               false, false },
        { &MASTER,    &trackCollapsed,         false, false },
        { &LANE,      &laneCollapsed,          true,  false },
        { &DEVICE,    &deviceOff,              true,  false },
        { &DEVICE,    &pluginInstrument,       true,  false },
        { &CONTAINER, &deviceOff,              true,  false },
        { &CONTAINER, &containerInstrument,    true,  false },
        { &CHAIN,     &chainMute,              true,  false },
        { &CHAIN,     &chainSolo,              true,  false },
        { &SEND,      &sendPreFader,           true,  false },
        { &MODULATOR, &deviceOff,              true,  false },
        { &CLIP,      &clipMute,               true,  false },
        { &CLIP,      &clipReversed,           true,  false },
        { &NOTE,      &noteMute,               true,  false },
        { &NOTE,      &noteSlide,              true,  false },
        { &NOTE,      &notePortamento,         true,  false },
    };
    // clang-format on

    return switches;
}

//==============================================================================
SongState makeNewSong()
{
    // A song of its own, numbering its items itself: its tempo map and its master (the loader's completion makes them, the
    // master's IDs first: SongLoader.h, loadSong()), and one empty track, which the tracks' setters put in its values (outside
    // its history: no undo step).
    xml::Document empty;
    empty.addElement (xml::Node::none, schema::PHAZITE.getNameID(), schema::PHAZITE.getCharPointer().getAddress());
    const auto loaded = loadSong (empty, {});
    jassert (loaded.has_value()); // a song's root, which loadSong() takes
    const auto song = makeSong (loaded.value_or (SongState {}));

    {
        const Song::OutsideHistory outside (*song);
        ensureTracks (*song, 1);
    }

    return getSongState (*song);
}

Song::Ptr createSong (const juce::File& file)
{
    return makeSong (makeNewSong(), file);
}

juce::File getDefaultProjectsFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (appName).getChildFile ("Projects");
}

namespace
{
    // A song made of a state, its file and its cache folder given; without the frozen files that are gone, on its switches,
    // outside the history, as no undo can bring them back now (Freeze.h: forgetMissingFrozenFiles()); and playing from its
    // start. None of it is the user's change, so it is neither an undo step nor an unsaved change: no listener is there yet,
    // and the history is cleared.
    Song::Ptr makeSongOf (SongState state, const juce::File& file, const juce::File& cacheFolder)
    {
        Song::Ptr song (new Song (std::move (state)));
        song->setFile (file);
        song->setCacheFolder (cacheFolder);

        {
            const Song::OutsideHistory outside (*song);
            forgetMissingFrozenFiles (*song);
        }

        // Playing from its start: where it plays from is the song's own, outside the history (SongOwnValue.h: setSongOutside()).
        auto outside = getSongOutside (*song);
        outside.playStart = 0.0;
        setSongOutside (*song, std::move (outside));

        song->getHistory().clear();
        return song;
    }
} // namespace

Song::Ptr makeSong (SongState state, const juce::File& file, const juce::File& cacheFolder)
{
    jassert (isMainThread());
    return makeSongOf (std::move (state), file, cacheFolder);
}

std::unique_ptr<Project> Project::create (const juce::File& parentFolder, const juce::String& name, juce::String& error,
                                          const std::function<void (Song&)>& addContent)
{
    jassert (isMainThread());

    const auto folder = makeProjectFolder (parentFolder, name, error);

    if (folder == juce::File())
        return {};

    const auto file = folder.getChildFile (folder.getFileName() + fileExtension);
    auto song = makeSong (makeNewSong(), file, getCacheFolder (file));

    // What it starts with goes into its first save: no undo step, and no unsaved change.
    if (addContent != nullptr)
    {
        addContent (*song);
        song->getHistory().clear();
    }

    std::unique_ptr<Project> project (new Project (std::move (song), file));

    for (const auto& subfolder :
         { project->getAudioFolder(), project->getGeneratedFolder(), project->getRendersFolder(), project->getBackupsFolder() })
        subfolder.createDirectory();

    // A first save that fails takes the folder made for it along, the project first, so that the name can be tried again:
    // nothing else was there, as makeProjectFolder() makes only a folder that wasn't.
    if (const auto result = project->save(); result.failed())
    {
        error = result.getErrorMessage();
        project.reset();
        folder.deleteRecursively();
        return {};
    }

    return project;
}

std::unique_ptr<Project> Project::open (const juce::File& given, bool restoreAutosave, juce::String& error, juce::String* notRestored)
{
    jassert (isMainThread());

    // Its file as the file system spells it, so that its folder compares alike with the folders the app keeps (RealPath.h).
    const auto projectFile = getRealPath (given);

    if (! projectFile.existsAsFile())
    {
        error = words::files::fileMissing (projectFile.getFullPathName());
        return {};
    }

    // An autosave that doesn't read (cut short by a crash as it was written, say) gives way to the project file. Each read by
    // Phazite's reader and loaded into values (SongLoader.h: readSongFile()), its sound files against the project's folder.
    const auto autosaveFile = getAutosaveFile (projectFile);
    juce::String whyNot;
    auto state = restoreAutosave && autosaveFile.existsAsFile() ? readSongFile (autosaveFile, whyNot) : std::nullopt;
    const auto useAutosave = state.has_value();

    if (restoreAutosave && autosaveFile.existsAsFile() && ! useAutosave && notRestored != nullptr)
        *notRestored = words::files::autosaveUnreadable (projectFile.getFileNameWithoutExtension());

    if (! useAutosave)
        state = readSongFile (projectFile, whyNot);

    if (! state.has_value())
    {
        error = words::files::couldntRead (projectFile.getFullPathName(), whyNot);
        return {};
    }

    auto song = makeSong (std::move (*state), projectFile, getCacheFolder (projectFile));
    std::unique_ptr<Project> project (new Project (std::move (song), projectFile));

    if (useAutosave)
    {
        project->forgetSavedState(); // the restored changes aren't in the project file yet
        project->autosavedAt = autosaveFile.getLastModificationTime().toMilliseconds();
    }

    return project;
}

std::unique_ptr<Project> Project::openWithSong (const juce::File& projectFile, SongState state)
{
    jassert (isMainThread());

    auto song = makeSong (std::move (state), projectFile, getCacheFolder (projectFile));
    std::unique_ptr<Project> project (new Project (std::move (song), projectFile));
    project->forgetSavedState(); // not in the project file until it is saved
    return project;
}

std::pair<juce::File, std::optional<SongState>> Project::readNewestBackup (const juce::File& projectFile)
{
    // Its backups, oldest first, and its autosave among them by its time (before a backup of the same time).
    auto copies = findBackups (projectFile);

    if (const auto autosave = getAutosaveFile (projectFile); autosave.existsAsFile())
    {
        const auto time = autosave.getLastModificationTime().toMilliseconds();
        copies.insert (std::find_if (copies.begin(), copies.end(), [time] (const Backup& b) { return b.time >= time; }),
                       Backup { autosave, time, 0 });
    }

    // Each loaded as the project's file is, against the project's folder (where the song is put back).
    for (auto copy = copies.rbegin(); copy != copies.rend(); ++copy)
    {
        auto bytes = std::make_shared<juce::MemoryBlock>();
        juce::String whyNot;

        if (copy->file.loadFileAsData (*bytes))
            if (auto song = readSongText (std::move (bytes), projectFile.getParentDirectory(), whyNot))
                return { copy->file, std::move (*song) };
    }

    return {};
}

bool Project::hasNewerAutosave (const juce::File& projectFile)
{
    const auto autosaveFile = getAutosaveFile (projectFile);
    return autosaveFile.existsAsFile() && autosaveFile.getLastModificationTime() >= projectFile.getLastModificationTime();
}

juce::File Project::getAutosaveFile (const juce::File& projectFile)
{
    return projectFile.getSiblingFile ("Backups").getChildFile (projectFile.getFileNameWithoutExtension() + " (autosave)" + fileExtension);
}

namespace
{
    // What a take's journal's name begins with, after the project's, and ends with.
    constexpr const char *takeJournalMark = " (recording ", *takeJournalEnd = ").jsonl"; // not user text: a file's name
} // namespace

std::vector<juce::File> Project::findTakeJournals (const juce::File& projectFile)
{
    std::vector<juce::File> journals;
    const auto start = projectFile.getFileNameWithoutExtension() + takeJournalMark;

    // By the whole of their names (getNewTakeJournalFile()): another project's beside this one can begin with this one's. And
    // none that is a link to another place, whose file is none of Phazite's to write into (JUCE workaround W35:
    // docs/juce-workarounds.md).
    for (const auto& file : projectFile.getSiblingFile ("Backups").findChildFiles (juce::File::findFiles, false, "*.jsonl"))
        if (const auto name = file.getFileName();
            name.startsWith (start) && name.endsWith (takeJournalEnd)
            && name.substring (start.length(), name.lastIndexOfChar (')')).containsOnly ("0123456789- ")
            && ! (file.isSymbolicLink() && isLinkElsewhere (file, true, file.getLinkedTarget())))
            journals.push_back (file);

    std::sort (journals.begin(), journals.end(),
               [] (const juce::File& a, const juce::File& b) { return a.getFileName().compare (b.getFileName()) < 0; });
    return journals;
}

juce::File Project::getNewTakeJournalFile (const juce::File& projectFile)
{
    // Named after when the take began, with a number after it for another within the second.
    const auto folder = projectFile.getSiblingFile ("Backups");
    const auto name =
        projectFile.getFileNameWithoutExtension() + takeJournalMark + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S");

    for (int number = 1;; ++number)
        if (const auto file = folder.getChildFile ((number == 1 ? name : name + " " + juce::String (number)) + takeJournalEnd);
            ! file.exists())
            return file;
}

//==============================================================================
namespace
{
    std::atomic<int> treesMadeByWriters { 0 }; // Project::countTreesMadeByWriters()
} // namespace

class Project::BackgroundWriter : private juce::Thread
{
public:
    BackgroundWriter()
        : juce::Thread ("Phazite autosave")
    {
    }

    // A write under way is never cut short (run() doesn't check), however long the drive takes, as the autosave a recording's
    // end starts may meet a drive that stalls: a time limit here would end the thread with Windows' TerminateThread, which can
    // leave the file broken and a lock of the heap's or the C runtime's held.
    ~BackgroundWriter() override { stopThread (-1); }

    bool isBusy() const noexcept { return busy.load(); }
    bool takeFailure() noexcept { return failed.exchange (false); }
    juce::int64 getWrittenAt() const noexcept { return writtenAt.load(); } // the last whole write, or 0
    void forgetWritten() noexcept { writtenAt = 0; }
    void wait() { waitForThreadToExit (-1); } // the write under way, which a save of the same file mustn't overlap

    // Writes the song a state holds into a file: its text made here (SongState.h: writeProjectText()), on this
    // thread, which takes the state for its own and lets it go once written (its values shared with the song's, their counts
    // atomic: SongState.h). With a time to back up at, the file as it is goes into the backups first (backUpProjectFile(),
    // at that time), so that the backup is of the file the write replaces.
    void write (SongState song, const juce::File& target, std::optional<juce::int64> backUpAt = std::nullopt)
    {
        jassert (! isBusy());
        wait(); // the last write's thread, which has finished its work, is gone
        state = std::move (song);
        file = target;
        backupDue = backUpAt;
        writing = true;
        busy = true;
        startThread();
    }

    // The file backed up alone, at a time (backUpProjectFile()), with no write after: a save by hand's backup, which it waits
    // for before it writes the file on the message thread.
    void backUp (const juce::File& target, juce::int64 at)
    {
        jassert (! isBusy());
        wait();
        state = {};
        file = target;
        backupDue = at;
        writing = false;
        busy = true;
        startThread();
    }

    // What came of the last backup asked for, once it is over (none since it was last taken, or none asked for).
    BackupOutcome takeBackupOutcome() noexcept { return backupOutcome.exchange (BackupOutcome::none); }

    // A test's hold at the start of each write (Project::setWriteStartForTests()): set once the last write's thread is gone,
    // read by the writer's thread started after.
    void setAtStart (std::function<void()> called)
    {
        wait();
        jassert (! isBusy());
        atStart = std::move (called);
    }

private:
    SongState state;
    juce::File file;
    std::optional<juce::int64> backupDue; // when the file is backed up first, if it is
    bool writing = false;                 // the state into the file, after the backup if any
    std::function<void()> atStart;
    std::atomic<bool> busy { false }, failed { false };
    std::atomic<juce::int64> writtenAt { 0 }; // in milliseconds since 1970
    std::atomic<BackupOutcome> backupOutcome { BackupOutcome::none };

    void run() override
    {
        if (backupDue.has_value())
            backupOutcome = backUpProjectFile (file, *backupDue);

        if (! writing)
        {
            busy = false;
            return;
        }

        if (atStart != nullptr)
            atStart();

        const auto treesBefore = countTreesMadeOnThisThread();

        if (writeProjectFile (state, file).wasOk())
            writtenAt = juce::Time::currentTimeMillis();
        else
            failed = true;

        treesMadeByWriters += countTreesMadeOnThisThread() - treesBefore;

        state = {}; // let go of here
        busy = false;
    }
};

namespace
{
    // Why nothing writes the song while a version is open in its place that can't go yet (VersionsModel.h: backToNow()).
    constexpr auto notWhileShowing = words::files::versionOpen;

    // The song's names of where it stands in its versions (Schema.h: versionsBranch, versionsBase), as it holds them now
    // (SongOwnValue.h: getSongStanding()), given to the values kept with a copy of it as it was saved (WholeState.h:
    // SongState, its songStanding, which its whole copy writes them from): each the song's, none where it has none.
    void writeNamesNow (const Song& song, SongState& saved)
    {
        const auto& standing = getSongStanding (song);
        saved.songStanding.versionsBranch = standing.versionsBranch;
        saved.songStanding.versionsBase = standing.versionsBase;
    }
} // namespace

Project::Project (Song::Ptr s, const juce::File& f)
    : song (std::move (s)),
      idCountAsOpened (song->getIDCount()),
      file (f),
      autosaveWriter (std::make_unique<BackgroundWriter>()),
      namesWriter (std::make_unique<BackgroundWriter>())
{
    // The song's cache folder, where its frozen tracks' files are, is the project's Cache folder. Closing the project empties
    // it of what nothing uses; opening it doesn't, as clips find the renders they use only when they play.
    song->setCacheFolder (getCacheFolder());
    rememberSavedState(); // what opening made of it isn't a change
    changesOutsideHistory = getOwnChangesOutsideHistory();
    song->getValues()->addListener (this);

    // While the song shows another (a version open: Song::setShowingOther()), its unsaved mark is held as it was as that
    // began, compared now: what the other changes is noted, and compared once it went (compareWithSavedState()), and neither
    // its changes nor its plug-ins' own changes meanwhile count as the project's (a save in the background finishes as saved).
    song->setShowingHeard (
        [this] (bool showing)
        {
            if (showing)
            {
                compareWithSavedState();
                outsideAtShowing = song->getChangesOutsideHistory();
            }
            else
            {
                outsideWhileShowing += song->getChangesOutsideHistory() - outsideAtShowing;
            }
        });
}

int Project::getOwnChangesOutsideHistory() const
{
    const auto all = song->getChangesOutsideHistory();
    return all - outsideWhileShowing - (song->isShowingOther() ? all - outsideAtShowing : 0);
}

Project::~Project()
{
    jassert (isMainThread());
    song->setShowingHeard (nullptr);

    // The versions' names, if they still wait to be written (versionsMoved()): at once, as the project closes.
    stopTimer();
    cancelPendingUpdate();
    const auto namesFailedNow = takeNamesWritten(); // a write of them under way finished first, pending again if it failed
    namesWriter = nullptr;
    autosaveWriter->wait();

    // A backup that save made first and couldn't make goes into the log as the project closes, with no alert for a project
    // that is going (after a Save As that worked, say); it is told when the project is next open and saved, if it fails again.
    onBackupFailed = [] (const juce::String& message) { juce::Logger::writeToLog (message); };
    finishBackgroundSave(); // a save in the background under way, which took them along: pending again if it failed
    compareWithSavedState();

    if (namesPending && ! changedSinceSave && savedState.has_value())
    {
        writeNamesNow (*song, *savedState);

        // At once, as the project closes (a write on this thread: its text made here).
        if (writeProjectFile (*savedState, file).wasOk())
            namesPending = false;
    }

    // A write of them that failed, and wasn't made good as it closed: told, once, as the timer tells one.
    if (namesFailedNow && namesPending)
        tellNamesFailed();

    autosaveWriter = nullptr; // before the autosave goes
    song->getValues()->removeListener (this);
    getAutosaveFile (file).deleteFile();
    purgeCache (*song);
}

bool Project::hasUnsavedChanges()
{
    jassert (isMainThread());
    compareWithSavedState();
    return changedSinceSave;
}

bool Project::checkUnsavedChanges()
{
    jassert (isMainThread());

    if (! hasUnsavedChanges() || song->isShowingOther()) // its mark held (compareWithSavedState())
        return changedSinceSave;

    {
        const juce::ScopedValueSetter<bool> writing (isWriting, true); // what saving stores isn't a change by the user
        storeForSaving (*song);
    }

    if (! isWholeAsSaved())
        return true; // changedSinceSave stays as it was, true

    // The song is as saved after all.
    changedSinceSave = changedSinceAutosave = false;
    changesOutsideHistory = getOwnChangesOutsideHistory();
    clearToCompare();
    return false;
}

juce::Result Project::save()
{
    jassert (isMainThread());

    // What is being tried in place (Swap) is kept first, as its own step: the file holds what is heard. Another song shown for
    // a while (a version open) goes first: the file holds the song's own, never the other (which can't go while a render has
    // it, whose step lands in it as it ends).
    if (! Trial::putBackShowing (*song))
        return juce::Result::fail (notWhileShowing);

    Trial::keepOpenTrial (*song);

    // An autosave or a save in the background being written, which this makes old: as long as the drive takes to write the
    // project file (a save in the background backs it up first, at most every backupMinutes), as an earlier save by hand
    // took to write it on this thread.
    autosaveWriter->wait();
    tellBackupOutcome();    // the backup that save made first, if it made one
    takeNamesWritten();     // and the versions' names being written into the file, which this writes too
    backgroundSave.reset(); // and a save in the background, which this overtakes

    // The file as it is into the backups, on the writer's thread, before this replaces it: the message thread asks the disk
    // nothing for it, and waits for it as it waits for its own write.
    backedUpAt = getBackupTime();
    autosaveWriter->backUp (file, backedUpAt);
    autosaveWriter->wait();
    tellBackupOutcome();

    // The song's state taken once: written whole (its text made here, as this save writes on the message thread), then the
    // saved copy (nothing changes it between the two).
    SongState copy;

    {
        const juce::ScopedValueSetter<bool> writing (isWriting, true); // what saving stores isn't a change by the user
        storeForSaving (*song);
        compareStoredStates(); // should the write fail, which leaves them out of the file (one that works forgets this)
        copy = getSongState (*song);

        if (const auto written = writeProjectFile (copy, file); written.failed())
            return juce::Result::fail (words::files::couldntSave (file.getFullPathName(), written.getErrorMessage()));
    }

    changedSinceSave = false;
    changedSinceAutosave = false;
    namesPending = namesFailed = false;                    // the versions' names went with the song
    changesOutsideHistory = getOwnChangesOutsideHistory(); // stored in the song as it saved
    rememberSavedState (std::move (copy));                 // what the file holds now
    getAutosaveFile (file).deleteFile();
    autosavedAt = 0;
    autosaveWriter->forgetWritten();
    return juce::Result::ok();
}

juce::Result Project::autosave()
{
    jassert (isMainThread());

    if (! Trial::putBackShowing (*song)) // as save() does; nothing while it can't
        return juce::Result::ok();

    autosaveWriter->wait();
    namesWriter->wait(); // or the project's file would be the newer of the two (hasNewerAutosave())
    compareWithSavedState();

    if (! changedSinceAutosave)
        return juce::Result::ok();

    const auto target = getAutosaveFile (file);
    target.getParentDirectory().createDirectory();

    {
        const juce::ScopedValueSetter<bool> writing (isWriting, true);
        storeForSaving (*song);
        compareStoredStates(); // which the project file doesn't hold

        if (const auto written = writeProjectFile (getSongState (*song), target); written.failed())
            return juce::Result::fail (words::files::couldntWriteAutosave (target.getFullPathName(), written.getErrorMessage()));
    }

    changedSinceAutosave = false;
    autosavedAt = juce::Time::currentTimeMillis();
    return juce::Result::ok();
}

bool Project::hasChangesToAutosave()
{
    jassert (isMainThread());
    compareWithSavedState();
    return changedSinceAutosave;
}

void Project::autosaveInBackground()
{
    jassert (isMainThread());

    if (! Trial::putBackShowing (*song)) // as save() does; nothing while it can't
        return;

    compareWithSavedState();

    if (! changedSinceAutosave || autosaveWriter->isBusy() || namesWriter->isBusy())
        return;

    const auto target = getAutosaveFile (file);
    target.getParentDirectory().createDirectory();

    {
        const juce::ScopedValueSetter<bool> writing (isWriting, true);
        storeForSaving (*song);
        compareStoredStates();                                // which the project file doesn't hold
        autosaveWriter->write (getSongState (*song), target); // its text made on the writer's thread, no tree between
    }

    changedSinceAutosave = false;
}

bool Project::isAutosaving() const
{
    return autosaveWriter->isBusy();
}

void Project::saveInBackground()
{
    jassert (isMainThread());

    if (! Trial::putBackShowing (*song)) // as save() does; nothing while it can't
        return;

    compareWithSavedState();

    // Also for the versions' names alone, where a write of them failed (namesPending).
    if ((! changedSinceSave && ! (namesPending && namesFailed)) || autosaveWriter->isBusy() || backgroundSave.has_value()
        || namesWriter->isBusy())
        return;

    // The previous file into the backups every few minutes, not at every save: by the writer's thread, before it writes over it.
    std::optional<juce::int64> backUpAt;

    if (const auto now = getBackupTime(); now - backedUpAt >= (juce::int64) backupMinutes * 60 * 1000)
    {
        backUpAt = now;
        backedUpAt = now;
    }

    {
        const juce::ScopedValueSetter<bool> writing (isWriting, true);
        storeForSaving (*song);
        // The saved copy once it is written (finishBackgroundSave()), and the song written whole from it, its text made on the
        // writer's thread, with no tree between.
        backgroundSave = getSongState (*song);
        autosaveWriter->write (*backgroundSave, file, backUpAt);
    }

    namesPending = false; // in what it writes; pending again if the write fails (finishBackgroundSave())

    changesAtBackgroundSave = changeCount;
    outsideAtBackgroundSave = getOwnChangesOutsideHistory();
}

bool Project::finishBackgroundSave()
{
    jassert (isMainThread());

    if (! backgroundSave.has_value() || autosaveWriter->isBusy())
        return true;

    auto written = std::move (*backgroundSave);
    backgroundSave.reset();
    tellBackupOutcome(); // the backup it made first, if it made one

    if (autosaveWriter->takeFailure())
    {
        namesPending = namesPending || written.songStanding.versionsBase.isNotEmpty() || written.songStanding.versionsBranch.isNotEmpty();
        return false; // its changes are still to save
    }

    // What the file holds now: saved, unless the song changed since it was copied. What is noted to compare stays, compared
    // with this copy at the next check: what a store wrote since without a notification (compareStoredStates()).
    setSavedState (std::move (written));
    changesOutsideHistory = outsideAtBackgroundSave;

    if (changeCount == changesAtBackgroundSave && getOwnChangesOutsideHistory() == outsideAtBackgroundSave)
    {
        changedSinceSave = changedSinceAutosave = false;
        getAutosaveFile (file).deleteFile();
        autosavedAt = 0;
        autosaveWriter->forgetWritten();
    }

    return true;
}

std::optional<juce::Time> Project::getLastAutosave() const
{
    jassert (isMainThread());

    if (const auto latest = std::max (autosavedAt, autosaveWriter->getWrittenAt()); latest > 0)
        return juce::Time (latest);

    return std::nullopt;
}

bool Project::takeAutosaveFailure()
{
    if (! autosaveWriter->takeFailure())
        return false;

    changedSinceAutosave = true; // written again at the next
    return true;
}

std::unique_ptr<ProgressItem> Project::saveCopyAs (const juce::File& parentFolder, const juce::String& name,
                                                   std::function<void (const juce::Result&, const juce::File&)> onFinished)
{
    jassert (isMainThread());

    if (! Trial::putBackShowing (*song)) // as save() does
    {
        onFinished (juce::Result::fail (notWhileShowing), {});
        return {};
    }

    if (takeNamesWritten()) // the versions' names being written into the file, written first
        tellNamesFailed();

    // The new project's file, once its folder is whole and in its place, the song written into it there (finishCopyAs()).
    return startFolderCopy (
        parentFolder, name, [this] (const juce::File& copy, const juce::File& folder) { return finishCopyAs (copy, folder); },
        [callback = std::move (onFinished)] (const juce::Result& result, const juce::File& folder)
        { callback (result, result.wasOk() ? folder.getChildFile (folder.getFileName() + fileExtension) : juce::File()); });
}

juce::Result Project::finishCopyAs (const juce::File& copy, const juce::File& folder)
{
    jassert (isMainThread());

    if (const auto placed = putInPlace (copy, folder); placed.failed())
        return placed;

    // The song as it is now, its plug-ins' own states with it: the window held it as the folders were copied.
    const auto newFile = folder.getChildFile (folder.getFileName() + fileExtension);
    const juce::ScopedValueSetter<bool> writing (isWriting, true);
    storeForSaving (*song);
    compareStoredStates(); // which this project's file doesn't hold

    // An instrument kept in this project's folder but outside what the copy takes along named by its whole path, as the
    // copy's folder doesn't hold it (InstrumentPaths.h: nameInstrumentsForCopy()).
    const auto oldFolder = song->getFile().getParentDirectory();
    juce::Array<juce::File> copied;

    for (const auto* name : foldersCopied)
        copied.add (oldFolder.getChildFile (name));

    if (const auto written = writeProjectFile (nameInstrumentsForCopy (getSongState (*song), oldFolder, folder, copied), newFile);
        written.failed())
    {
        folder.deleteRecursively(); // so that the name can be tried again
        return juce::Result::fail (words::files::couldntWriteFile (newFile.getFullPathName(), written.getErrorMessage()));
    }

    return juce::Result::ok();
}

//==============================================================================
// A first save's or Save As's copy of the project's folders on a background thread, as its progress window shows it: all but
// the versions on a thread of its own, then the versions by what writes them (VersionsCopier: the history's thread), each
// piece counted and Cancel stopping either; then, on the message thread, what makes a project of it (finishing:
// finishMoveTo(), finishCopyAs()). Deleted before then, it stops the copy and deletes what was copied.
class Project::FolderCopy final : public ProgressItem,
                                  private juce::Timer
{
public:
    FolderCopy (Project& p, juce::File into, juce::File becomes, FoldersToCopy what, juce::int64 versionsBytes, CopyFinishing then,
                CopyFinished callback)
        : project (p),
          copy (std::move (into)),
          folder (std::move (becomes)),
          list (std::move (what)),
          bytes (list.bytes + versionsBytes),
          finishing (std::move (then)),
          onFinished (std::move (callback))
    {
        const auto from = project.getFolder();
        const auto versionsWithTheRest = project.versionsCopier.copy == nullptr;
        jobs.add (
            [this, from, versionsWithTheRest] (const BackgroundJobs::ShouldStop& shouldStop)
            {
                result = copyFolders (from, copy, list, shouldStop, state->copied);

                if (result.wasOk() && versionsWithTheRest)
                    result = copyVersions (from, copy, shouldStop, state->copied);

                done = true;
            });

        startTimer (50);
    }

    ~FolderCopy() override
    {
        stopTimer();
        *alive = false;
        jobs.removeAll (true); // asked to stop between pieces, and waited for

        // The versions' copy on the history's thread, asked to stop and waited for while it runs (no more than a piece).
        state->stop = true;

        if (state->running.load())
            state->finished.wait (-1);

        if (! finished)
            copy.deleteRecursively();

        endVersionsCopy();
    }

    float getProgress() const override
    {
        return bytes > 0 ? juce::jlimit (0.0f, 1.0f, (float) ((double) state->copied.load() / (double) bytes)) : 1.0f;
    }

    juce::String getTitle() const override { return words::files::saving (folder.getFileName()); }

private:
    // What the versions' copy on another thread shares with this, which may go first.
    struct State
    {
        std::atomic<juce::int64> copied { 0 };
        std::atomic<bool> stop { false }, running { false };
        juce::WaitableEvent finished { true };
    };

    Project& project;
    const juce::File copy, folder;
    const FoldersToCopy list;
    const juce::int64 bytes; // the versions' too
    const CopyFinishing finishing;
    const CopyFinished onFinished;
    const std::shared_ptr<State> state = std::make_shared<State>();
    const std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    std::atomic<bool> done { false };
    juce::Result result = juce::Result::ok(); // the job's, read once done is set
    bool finished = false, versionsCopying = false;
    BackgroundJobs jobs { "Phazite project copy", 1, juce::Thread::Priority::normal };

    void timerCallback() override
    {
        if (! done)
            return;

        stopTimer();

        if (result.failed() || project.versionsCopier.copy == nullptr)
        {
            finish (result);
            return;
        }

        // The versions, by the history's thread, after every write it was given; what it is asked for from now waits.
        versionsCopying = true;
        project.versionsCopier.copy (
            [state = state, from = project.getFolder(), to = copy] (const BackgroundJobs::ShouldStop& shouldStop)
            {
                // Running, then the stop looked at: this sees a stop asked for first, or ~FolderCopy() sees it running.
                state->running = true;
                const auto stopped = [&state, &shouldStop] { return state->stop.load() || shouldStop(); };
                const auto copied =
                    stopped() ? juce::Result::fail (words::files::copyCancelled) : copyVersions (from, to, stopped, state->copied);
                state->running = false;
                state->finished.signal();
                return copied;
            },
            [this, alive = alive] (const juce::Result& copied)
            {
                if (*alive)
                    finish (copied);
            });
    }

    void finish (const juce::Result& copied)
    {
        finished = true;
        auto moved = copied.wasOk() ? finishing (copy, folder) : copied;

        if (moved.failed())
            copy.deleteRecursively();

        endVersionsCopy(); // the history follows the project, wherever it is now, and what waited goes on

        // Last, through a copy: the progress window may delete this, and the function with it, as it is told.
        if (const auto callback = onFinished; callback != nullptr)
            callback (moved, folder);
    }

    void endVersionsCopy()
    {
        if (std::exchange (versionsCopying, false) && project.versionsCopier.end != nullptr)
            project.versionsCopier.end();
    }
};

std::unique_ptr<ProgressItem> Project::moveTo (const juce::File& parentFolder, const juce::String& name,
                                               std::function<void (const juce::Result&)> onFinished)
{
    jassert (isMainThread());

    if (! Trial::putBackShowing (*song)) // as save() does
    {
        onFinished (juce::Result::fail (notWhileShowing));
        return {};
    }

    autosaveWriter->wait(); // its autosave goes with it
    if (takeNamesWritten()) // and its file whole, the versions' names in it, before the copy reads it
        tellNamesFailed();

    return startFolderCopy (
        parentFolder, name, [this] (const juce::File& copy, const juce::File& folder) { return finishMoveTo (copy, folder); },
        [callback = std::move (onFinished)] (const juce::Result& result, const juce::File&) { callback (result); });
}

std::unique_ptr<ProgressItem> Project::startFolderCopy (const juce::File& parentFolder, const juce::String& name, CopyFinishing finishing,
                                                        CopyFinished onFinished)
{
    juce::String error;
    const auto folder = findNewProjectFolder (parentFolder, name, error);
    const auto copy = folder != juce::File() ? makeCopyFolder (folder, leftoverRemovals, error) : juce::File();

    if (copy == juce::File())
    {
        onFinished (juce::Result::fail (error), {});
        return {};
    }

    // The versions last (copyVersions()), counted with the rest. Always in the background, however little there is: the
    // message thread waits neither for the copy nor for the history's writes the versions' copy comes after (a commit being
    // written), and a file another program holds a moment is tried again there, which it can't be on the message thread.
    auto list = listFoldersToCopy (getFolder(), FoldersListed::allButVersions);

    if (hasTakesLeft())
        list.folders.push_back (getBackupsFolder());

    for (const auto& journal : takesLeft)
        if (journal.existsAsFile())
        {
            list.files.push_back (
                { journal, journal.getSize(), journal.getLastModificationTime(), getJournalInCopy (journal, file, folder.getFileName()) });
            list.bytes += list.files.back().size;
        }

    const auto versionsBytes = listFoldersToCopy (getFolder(), FoldersListed::versions).bytes;
    return std::make_unique<FolderCopy> (*this, copy, folder, std::move (list), versionsBytes, std::move (finishing),
                                         std::move (onFinished));
}

void Project::setBackupTime (juce::int64 now)
{
    jassert (isMainThread());
    backupTime = now;
}

juce::Result Project::finishMoveTo (const juce::File& copy, const juce::File& folder)
{
    jassert (isMainThread());
    autosaveWriter->wait();
    if (takeNamesWritten()) // none into the file left behind once the project is in the copy
        tellNamesFailed();

    if (const auto placed = putInPlace (copy, folder); placed.failed())
        return placed;

    const auto oldFile = file;
    const auto oldAudioFolder = getAudioFolder();
    setFile (folder.getChildFile (folder.getFileName() + fileExtension));

    if (const auto result = save(); result.failed())
    {
        // A sound the save brought in, as it kept what was tried first (Swap), stays with the song, which names it now.
        for (const auto& sound : getAudioFolder().findChildFiles (juce::File::findFiles, false))
            if (const auto kept = oldAudioFolder.getChildFile (sound.getFileName()); ! kept.exists() && oldAudioFolder.createDirectory())
                sound.copyFileTo (kept);

        setFile (oldFile);
        folder.deleteRecursively(); // so that the name can be tried again
        return result;
    }

    // What they held is saved now: the autosave, and what the takes recorded so far wrote down, or, of those left for the next
    // opening, copied.
    getAutosaveFile (oldFile).deleteFile();

    for (const auto& journal : findTakeJournals (oldFile))
        journal.deleteFile();

    for (auto& journal : takesLeft)
        journal = folder.getChildFile (getJournalInCopy (journal, oldFile, folder.getFileName()));

    return juce::Result::ok();
}

void Project::setTakesLeft (std::vector<juce::File> journals)
{
    jassert (isMainThread());
    takesLeft = std::move (journals);
}

bool Project::hasTakesLeft() const
{
    jassert (isMainThread());
    return std::any_of (takesLeft.begin(), takesLeft.end(), [] (const juce::File& journal) { return journal.existsAsFile(); });
}

bool Project::hasKeptSounds() const
{
    jassert (isMainThread());
    return getGeneratedFolder().getNumberOfChildFiles (juce::File::findFiles, "*.wav") > 0;
}

void Project::setFile (const juce::File& newFile)
{
    // The song finds the files it plays by their paths relative to it; what plays it finds them again.
    file = newFile;
    song->setFile (newFile);
    song->setCacheFolder (getCacheFolder()); // the copy of the old one
    song->tellPlayedFilesChanged();
}

void Project::tellBackupOutcome()
{
    // One that can't be made is told, once until one is made again; the save went on without it.
    switch (autosaveWriter->takeBackupOutcome())
    {
        case BackupOutcome::none:
            break;
        case BackupOutcome::kept:
            backupFailed = false;
            break;
        case BackupOutcome::failed:
            if (! std::exchange (backupFailed, true) && onBackupFailed != nullptr)
                onBackupFailed (words::files::backupFailed (getBackupsFolder().getFullPathName()));
            break;
    }
}

void Project::clearToCompare()
{
    mayHaveChanged = comparingClipsWhole = tempoToCompare = false;
    chordLaneToCompare = false;
    songOwnToCompare = false;
    midiLinksToCompare = false;
    sectionsToCompare = false;
    comparingModulationWhole = false;
    modulatorsToCompare.clear();
    modulatorOwnersToCompare.clear();
    comparingSendsWhole = false;
    sendsToCompare.clear();
    sendTracksToCompare.clear();
    comparingDevicesWhole = false;
    devicesToCompare.clear();
    deviceOwnersToCompare.clear();
    comparingStoreWhole = false;
    storeToCompare.clear();
    channelsToCompare = false;
    notesToCompare.clear();
    clipsToCompare.clear();
    tracksToCompare.clear();
    clearCurvesToCompare();
    clearTracksToCompare();
}

void Project::setSavedState (SongState copy)
{
    savedState = std::move (copy);
}

void Project::rememberSavedState()
{
    rememberSavedState (getSongState (*song));
}

void Project::rememberSavedState (SongState copy)
{
    setSavedState (std::move (copy));
    clearToCompare();
}

void Project::forgetSavedState()
{
    // No song to compare with, so none is the same (isWholeAsSaved()): unsaved, whatever closing compares, until a save
    // remembers what it wrote.
    savedState.reset();
    clearToCompare();
    changedSinceSave = changedSinceAutosave = true;
}

namespace
{
    std::atomic<juce::int64> elementsComparedWithSaved { 0 };
    std::atomic<juce::int64> trackElementsWalkedWithSaved { 0 }; // Project::countTrackElementsWalkedWithSaved()

    void countTrackElementWalked()
    {
        trackElementsWalkedWithSaved.fetch_add (1, std::memory_order_relaxed);
    }

} // namespace

void Project::compareStoredStates()
{
    // Noted while the project has unsaved changes too: a save in the background under way (finishBackgroundSave()) may yet
    // make the copy it took the saved one, which this store came after.
    mayHaveChanged = true;
    channelsToCompare = true;
}

int Project::countTreesMadeByWriters()
{
    return treesMadeByWriters.load();
}

juce::int64 Project::countElementsCompared()
{
    return elementsComparedWithSaved.load (std::memory_order_relaxed);
}

juce::int64 Project::countTrackElementsWalkedWithSaved()
{
    return trackElementsWalkedWithSaved.load (std::memory_order_relaxed);
}

void Project::compareWithSavedState()
{
    // Nothing while the song shows another for a while (Song::isShowingOther(): a version open), whose changes are no unsaved
    // ones: the mark stays what it was as that began (compared then), and what changed meanwhile is compared once it went.
    if (song->isShowingOther())
        return;

    // A plug-in's own change, which a save stores in the song.
    if (const auto outside = getOwnChangesOutsideHistory(); outside != changesOutsideHistory)
    {
        changesOutsideHistory = outside;
        changedSinceSave = changedSinceAutosave = true;
    }

    // Nothing to compare while the project has unsaved changes: what was noted waits, for a save in the background that may
    // make what it wrote the saved copy (finishBackgroundSave()); a save clears it.
    if (! mayHaveChanged || changedSinceSave)
        return;

    // No saved copy (forgetSavedState()): none is the same. A store of the plug-ins' states (compareStoredStates()): the tracks
    // and the master whole, as values (WholeState.h: holdSameChannels()). Then the song's own.
    auto same = savedState.has_value();

    if (same && channelsToCompare)
    {
        elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);
        same = holdSameChannels (getSongState (*song), *savedState);
    }

    same = same && isSongOwnAsSaved(); // the song's own, by its values

    // What the values' listener marked of each area of the song, against the saved copy's: each area in turn, a line each, in
    // this order (the notes, the clips, the tempo map, the chord lane, the curves, the MIDI links, the sections, modulation, the
    // sends, the devices, the devices' store, the tracks), each asked only while all before it compare.
    same = same && areNotesAsSaved();
    same = same && areClipsAsSaved();
    same = same && isTempoMapAsSaved();
    same = same && isChordLaneAsSaved();
    same = same && areCurvesAsSaved();
    same = same && areMidiLinksAsSaved();
    same = same && areSectionsAsSaved();
    same = same && areModulatorsAsSaved();
    same = same && areSendsAsSaved();
    same = same && areDevicesAsSaved();
    same = same && isDeviceStoreAsSaved();
    same = same && areTracksAsSaved();

    clearToCompare();

    if (! same)
    {
        changedSinceSave = true;
        changedSinceAutosave = true;
    }
}

void Project::versionsMoved()
{
    // With unsaved changes, the file holds an older song, which the names it holds go with: these go with the song at its
    // next save, and into the autosave at the next. Without, into the file in the background, once nothing else writes it.
    // Whether it has any is found at the next turn (writeVersionsNames()), not here: a listener only marks, and reads
    // nothing of the song (model/base/internal/SongValues.h), as the comparison with the saved copy does.
    namesPending = true;

    if (changedSinceSave || ! savedState.has_value())
        changedSinceAutosave = true;
    else
        triggerAsyncUpdate();
}

void Project::handleAsyncUpdate()
{
    writeVersionsNames();
}

void Project::writeVersionsNames()
{
    if (! namesPending)
        return;

    compareWithSavedState();

    if (changedSinceSave || ! savedState.has_value())
    {
        changedSinceAutosave = true; // the next save writes them, and the next autosave holds them
        return;
    }

    // Not over another write of the file (a save in the background, or the names before): looked at again in a moment.
    if (autosaveWriter->isBusy() || backgroundSave.has_value() || namesWriter->isBusy())
    {
        startTimer (20);
        return;
    }

    // The file as it was saved, the song's names in it as they are now: no backup, as the song in it is the one backed up.
    writeNamesNow (*song, *savedState);

    namesWriter->write (*savedState, file); // its text made on the writer's thread, no tree between
    namesPending = false;
    namesWriting = true;
    startTimer (20);
}

bool Project::takeNamesWritten()
{
    // Its failure taken here, so that the timer tells none after a save that wrote them (the review of S4.5); said by that
    // save if it fails too, as pending, and by the others that take it (tellNamesFailed()). Whether it failed.
    namesWriter->wait();

    if (! std::exchange (namesWriting, false) || ! namesWriter->takeFailure())
        return false;

    namesPending = true;
    changedSinceAutosave = true;
    return true;
}

void Project::tellNamesFailed()
{
    if (! std::exchange (namesFailed, true) && onVersionsNamesFailed != nullptr)
        onVersionsNamesFailed (words::files::versionNamesFailed (file.getFullPathName()));
}

void Project::timerCallback()
{
    // A names write over: one that failed leaves them pending, for the next save to write, and is told once.
    if (namesWriting && ! namesWriter->isBusy())
    {
        if (takeNamesWritten())
            tellNamesFailed();
        else
            namesFailed = false;
    }

    if (namesWriting)
        return;

    stopTimer();

    if (namesPending && ! namesFailed)
        writeVersionsNames(); // what waited for another write of the file
}

bool Project::hasVersionsNamesWritten() const
{
    return ! namesPending && ! namesWriting;
}

bool Project::isWritingVersionsNames() const
{
    return namesWriter->isBusy();
}

void Project::clipNotesChanged (const std::vector<ClipID>& clips)
{
    // A change in each clip: counted, and compared when asked.
    if (isWriting)
        return;

    if (! song->isShowingOther())
        ++changeCount;

    if (changedSinceSave)
    {
        changedSinceAutosave = true;
        return;
    }

    mayHaveChanged = true;
    notesToCompare.insert (notesToCompare.end(), clips.begin(), clips.end());
}

void Project::tempoMapChanged()
{
    // Counted, and compared when asked.
    if (isWriting)
        return;

    if (! song->isShowingOther())
        ++changeCount;

    if (changedSinceSave)
    {
        changedSinceAutosave = true;
        return;
    }

    mayHaveChanged = true;
    tempoToCompare = true;
}

void Project::chordLaneChanged()
{
    // Counted, and compared when asked.
    if (isWriting)
        return;

    if (! song->isShowingOther())
        ++changeCount;

    if (changedSinceSave)
    {
        changedSinceAutosave = true;
        return;
    }

    mayHaveChanged = true;
    chordLaneToCompare = true;
}

void Project::songOwnChanged (const SongOwnChange&)
{
    markSongOwnChanged(); // every part counts (Schema.h: the outline, the notes, the numbering, patterns' speed, MERGING)
}

void Project::songStandingChanged (bool lastKey, bool versionsNames)
{
    if (isWriting)
        return;

    // Where the song stands: no change, its names into the file (versionsMoved()). The key set last: a change, as LASTKEY is
    // counted.
    if (versionsNames)
        versionsMoved();

    if (lastKey)
        markSongOwnChanged();
}

void Project::markSongOwnChanged()
{
    // Counted, and compared when asked.
    if (isWriting)
        return;

    if (! song->isShowingOther())
        ++changeCount;

    if (changedSinceSave)
    {
        changedSinceAutosave = true;
        return;
    }

    mayHaveChanged = true;
    songOwnToCompare = true;
}

void Project::midiLinksChanged()
{
    // Counted, and compared when asked.
    if (isWriting)
        return;

    if (! song->isShowingOther())
        ++changeCount;

    if (changedSinceSave)
    {
        changedSinceAutosave = true;
        return;
    }

    mayHaveChanged = true;
    midiLinksToCompare = true;
}

void Project::sectionsChanged (const std::vector<SectionID>&)
{
    // Counted, and compared when asked (the sections as one value).
    if (isWriting)
        return;

    if (! song->isShowingOther())
        ++changeCount;

    if (changedSinceSave)
    {
        changedSinceAutosave = true;
        return;
    }

    mayHaveChanged = true;
    sectionsToCompare = true;
}

void Project::curvesChanged (const std::vector<ParameterRef>& parameters)
{
    // Counted, and compared when asked; past mostToCompare curves, all of
    // them.
    if (isWriting)
        return;

    if (! song->isShowingOther())
        ++changeCount;

    if (changedSinceSave)
    {
        changedSinceAutosave = true;
        return;
    }

    mayHaveChanged = true;

    for (const auto& parameter : parameters)
        if (! comparingCurvesWhole && std::find (curvesToCompare.begin(), curvesToCompare.end(), parameter) == curvesToCompare.end())
            curvesToCompare.push_back (parameter);

    if (curvesToCompare.size() > mostToCompare)
        comparingCurvesWhole = true;
}

void Project::clearCurvesToCompare()
{
    curvesToCompare.clear();
    comparingCurvesWhole = false;
}

bool Project::areCurvesAsSaved() const
{
    if (curvesToCompare.empty())
        return true;

    // The curves' order, then each curve that changed, against the saved copy's, as values: or every curve, past
    // mostToCompare of them.
    const auto now = getSongState (*song);
    elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);

    if (comparingCurvesWhole)
        return holdSameCurves (now, *savedState);

    if (! holdSameCurveOrder (now, *savedState))
        return false;

    return std::all_of (curvesToCompare.begin(), curvesToCompare.end(),
                        [this, &now] (const ParameterRef& parameter)
                        {
                            elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);
                            return holdSameCurve (now, *savedState, parameter);
                        });
}

void Project::clipsChanged (const std::vector<SongValues::ClipChange>& clips, const std::vector<TrackID>& reordered)
{
    // Counted, and compared when asked.
    if (isWriting)
        return;

    if (! song->isShowingOther())
        ++changeCount;

    if (changedSinceSave)
    {
        changedSinceAutosave = true;
        return;
    }

    mayHaveChanged = true;

    for (const auto& change : clips)
    {
        // Changed in place: the clip; added, taken out or moved to another track: each track whole (holdSameTrackClips()).
        if (change.before == change.after)
        {
            if (comparingClipsWhole)
                tracksToCompare.insert (change.after);
            else
                clipsToCompare.emplace (change.id, change.after);

            continue;
        }

        for (const auto track : { change.before, change.after })
            if (track.isValid())
                tracksToCompare.insert (track);
    }

    tracksToCompare.insert (reordered.begin(), reordered.end());

    // Past mostToCompare clips, the track each was on, whole.
    if (! comparingClipsWhole && clipsToCompare.size() > mostToCompare)
    {
        comparingClipsWhole = true;

        for (const auto& entry : std::exchange (clipsToCompare, {}))
            tracksToCompare.insert (entry.second);
    }
}

bool Project::isTrackComparedWhole (TrackID track) const
{
    // Compared with the tracks whole anyway (holdSameChannels()), which finds it.
    return channelsToCompare && hasTrack (*song, track);
}

bool Project::areNotesAsSaved() const
{
    if (notesToCompare.empty())
        return true;

    // The clips whose notes changed, each in the song now: its value against the saved one, the same value or one alike.
    const auto now = getSongState (*song);
    return std::all_of (notesToCompare.begin(), notesToCompare.end(), [this, &now] (ClipID clip)
                        { return ! getClipTrack (*song, clip).isValid() || holdSameNotes (now, *savedState, clip); });
}

bool Project::areClipsAsSaved() const
{
    if (tracksToCompare.empty() && clipsToCompare.empty())
        return true;

    // The tracks whose clips were added, taken out or moved, and the clips changed in place, each against the saved copy's.
    const auto now = getSongState (*song);
    return std::all_of (tracksToCompare.begin(), tracksToCompare.end(),
                        [this, &now] (TrackID track) { return holdSameTrackClips (track, now); })
           && std::all_of (clipsToCompare.begin(), clipsToCompare.end(),
                           [this, &now] (const auto& entry) { return holdSameClip (entry.first, now); });
}

bool Project::isTempoMapAsSaved() const
{
    if (! tempoToCompare)
        return true;

    // The tempo map, against the saved copy's, as one value.
    elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);
    return holdSameTempoMap (getSongState (*song), *savedState);
}

bool Project::isSongOwnAsSaved() const
{
    if (! songOwnToCompare)
        return true;

    // The song's own value and the key set last (what of its standing counts: Schema.h), against the saved copy's kept values
    // (SongOwnArea.h: holdSameSongOwn()), as the whole comparison compares them (WholeState.h: holdSameSong()). No element
    // compared (countElementsCompared()), as a property of the root compared alone counted none.
    return holdSameSongOwn (getSongState (*song), *savedState);
}

bool Project::isChordLaneAsSaved() const
{
    if (! chordLaneToCompare)
        return true;

    // The chord lane, against the saved copy's, as one value, and whether each has one.
    elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);
    return holdSameChordLane (getSongState (*song), *savedState);
}

bool Project::areMidiLinksAsSaved() const
{
    if (! midiLinksToCompare)
        return true;

    // The MIDI links, against the saved copy's, as one value, and whether each has a MIDILINKS.
    elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);
    return holdSameMidiLinks (getSongState (*song), *savedState);
}

bool Project::areSectionsAsSaved() const
{
    if (! sectionsToCompare)
        return true;

    // The sections, against the saved copy's, as one value, and whether each has a SECTIONS.
    elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);
    return holdSameSections (getSongState (*song), *savedState);
}

void Project::modulationChanged (const std::vector<SongValues::ModulationChange>& modulators, const std::vector<ModulatorPlace>& reordered)
{
    // Counted, and compared when asked; past mostToCompare of them, the tracks
    // and the master whole.
    if (isWriting)
        return;

    if (! song->isShowingOther())
        ++changeCount;

    if (changedSinceSave)
    {
        changedSinceAutosave = true;
        return;
    }

    mayHaveChanged = true;

    if (comparingModulationWhole)
        return;

    const auto addOwner = [this] (const ModulatorPlace& owner)
    {
        if (std::find (modulatorOwnersToCompare.begin(), modulatorOwnersToCompare.end(), owner) == modulatorOwnersToCompare.end())
            modulatorOwnersToCompare.push_back (owner);
    };

    // One added, taken out or come to another place: its owners' order too, before and after, so that one taken out and put
    // back at another place before the comparison compares by where it is among its owner's others.
    for (const auto& modulator : modulators)
    {
        if (std::find (modulatorsToCompare.begin(), modulatorsToCompare.end(), modulator.id) == modulatorsToCompare.end())
            modulatorsToCompare.push_back (modulator.id);

        if (modulator.has (SongValues::ModulationChange::made))
        {
            if (modulator.wasThere)
                addOwner (modulator.before);

            if (modulator.isThere)
                addOwner (modulator.after);
        }
    }

    for (const auto& owner : reordered)
        addOwner (owner);

    if (modulatorsToCompare.size() + modulatorOwnersToCompare.size() > mostToCompare)
    {
        comparingModulationWhole = true;
        modulatorsToCompare.clear();
        modulatorOwnersToCompare.clear();
    }
}

bool Project::areModulatorsAsSaved() const
{
    if (! comparingModulationWhole && modulatorsToCompare.empty() && modulatorOwnersToCompare.empty())
        return true;

    // As values (WholeState.h), as the whole comparison compares them (holdSameSong(), each owner's list and
    // what is in it): past mostToCompare, the song's modulation whole; else each owner's order, then each modulator against
    // the saved copy's of its ID, its place among it, one compared each (a modulator gone from both is the same).
    const auto now = getSongState (*song);
    elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);

    if (comparingModulationWhole)
        return holdSameModulation (now, *savedState);

    return std::all_of (modulatorOwnersToCompare.begin(), modulatorOwnersToCompare.end(),
                        [this, &now] (const ModulatorPlace& owner) { return holdSameModulatorOrder (now, *savedState, owner); })
           && std::all_of (modulatorsToCompare.begin(), modulatorsToCompare.end(),
                           [this, &now] (ModulatorID id) { return holdSameModulator (now, *savedState, id); });
}

void Project::sendsChanged (const std::vector<SongValues::SendChange>& sends, const std::vector<TrackID>& reordered, const SongSends&)
{
    // Counted, and compared when asked; past mostToCompare of them, the sends
    // whole.
    if (isWriting)
        return;

    if (! song->isShowingOther())
        ++changeCount;

    if (changedSinceSave)
    {
        changedSinceAutosave = true;
        return;
    }

    mayHaveChanged = true;

    if (comparingSendsWhole)
        return;

    const auto addTrack = [this] (TrackID track)
    {
        if (track.isValid() && std::find (sendTracksToCompare.begin(), sendTracksToCompare.end(), track) == sendTracksToCompare.end())
            sendTracksToCompare.push_back (track);
    };

    // One added, taken out or come to another track: its tracks' order too, before and after, so that one taken out and put
    // back at another place before the comparison compares by where it is among its track's others.
    for (const auto& send : sends)
    {
        if (std::find (sendsToCompare.begin(), sendsToCompare.end(), send.id) == sendsToCompare.end())
            sendsToCompare.push_back (send.id);

        if (send.has (SongValues::SendChange::made))
        {
            addTrack (send.fromBefore);
            addTrack (send.fromAfter);
        }
    }

    for (const auto track : reordered)
        addTrack (track);

    if (sendsToCompare.size() + sendTracksToCompare.size() > mostToCompare)
    {
        comparingSendsWhole = true;
        sendsToCompare.clear();
        sendTracksToCompare.clear();
    }
}

void Project::devicesChanged (const std::vector<SongValues::DeviceChange>& devices, const std::vector<DevicePlace>& reordered,
                              const SongDevices&)
{
    // Counted, and compared when asked; past mostToCompare of them, the tracks
    // and the master whole.
    if (isWriting)
        return;

    if (! song->isShowingOther())
        ++changeCount;

    if (changedSinceSave)
    {
        changedSinceAutosave = true;
        return;
    }

    mayHaveChanged = true;

    if (comparingDevicesWhole)
        return;

    using Change = SongValues::DeviceChange;

    const auto addOwner = [this] (const DevicePlace& owner)
    {
        if (std::find (deviceOwnersToCompare.begin(), deviceOwnersToCompare.end(), owner) == deviceOwnersToCompare.end())
            deviceOwnersToCompare.push_back (owner);
    };

    // One added, taken out or come to another place: its owners' lists too, before and after, so that one taken out and put
    // back at another place before the comparison compares by where it is among its owner's others.
    for (const auto& device : devices)
    {
        if (std::find (devicesToCompare.begin(), devicesToCompare.end(), device.id) == devicesToCompare.end())
            devicesToCompare.push_back (device.id);

        if (! device.wasThere || ! device.isThere || device.has (Change::made) || device.has (Change::place))
        {
            if (device.wasThere)
                addOwner (getDeviceListPlace (device.before, device.form));

            if (device.isThere)
                addOwner (getDeviceListPlace (device.after, device.form));
        }
    }

    for (const auto& owner : reordered)
        addOwner (owner);

    if (devicesToCompare.size() + deviceOwnersToCompare.size() > mostToCompare)
    {
        comparingDevicesWhole = true;
        devicesToCompare.clear();
        deviceOwnersToCompare.clear();
    }
}

bool Project::areDevicesAsSaved() const
{
    if (! comparingDevicesWhole && devicesToCompare.empty() && deviceOwnersToCompare.empty())
        return true;

    // As values (WholeState.h), as the whole comparison compares them (holdSameSong(), each track's and the master's
    // devices): past mostToCompare, the song's devices whole; else each owner's list's order, then each device
    // against the saved copy's of its ID, its place among it, one compared each (one gone from both is the same). What the store
    // holds of each is the store's check (isDeviceStoreAsSaved()).
    const auto now = getSongState (*song);

    if (comparingDevicesWhole)
        return holdSameDevices (now, *savedState);

    for (const auto& owner : deviceOwnersToCompare)
    {
        elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);

        if (! holdSameDeviceOrder (now, *savedState, owner))
            return false;
    }

    return std::all_of (devicesToCompare.begin(), devicesToCompare.end(),
                        [this, &now] (DeviceID id)
                        {
                            elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);
                            return holdSameDevice (now, *savedState, id);
                        });
}

void Project::deviceStoreChanged (const std::vector<SongValues::DeviceStoreChange>& entries, const DeviceStore&)
{
    // Where the song's entries changed of an item it holds (a property it counts,
    // which a plug-in's state, program, format ID and version, its values set by hand and a chain's mute and solo all are):
    // counted, and compared when asked; past mostToCompare of them, the tracks and the master whole. A held value alone, and
    // what is written for an item the song doesn't hold (an answer of a plug-in a step took away), are no change of the
    // song's, as an answer written into a removed element wasn't.
    if (isWriting)
        return;

    std::vector<DeviceID> items;

    for (const auto& entry : entries)
        if (entry.changesSong && entry.isInSong && std::find (items.begin(), items.end(), entry.item) == items.end())
            items.push_back (entry.item);

    if (items.empty())
        return;

    if (! song->isShowingOther())
        ++changeCount;

    if (changedSinceSave)
    {
        changedSinceAutosave = true;
        return;
    }

    mayHaveChanged = true;

    if (comparingStoreWhole)
        return;

    for (const auto id : items)
        if (std::find (storeToCompare.begin(), storeToCompare.end(), id) == storeToCompare.end())
            storeToCompare.push_back (id);

    if (storeToCompare.size() > mostToCompare)
    {
        comparingStoreWhole = true;
        storeToCompare.clear();
    }
}

bool Project::isDeviceStoreAsSaved() const
{
    if (! comparingStoreWhole && storeToCompare.empty())
        return true;

    // As values (WholeState.h), as the whole comparison compares them (holdSameSong(), each device's and chain's the
    // song holds): past mostToCompare, the tracks and the master whole; else each item the song holds against the saved
    // copy's entries of its ID, one compared each (one the song no longer holds, or holds since, is the devices' to find:
    // areDevicesAsSaved()).
    const auto now = getSongState (*song);

    if (comparingStoreWhole)
        return holdSameChannels (now, *savedState);

    return std::all_of (storeToCompare.begin(), storeToCompare.end(),
                        [this, &now] (DeviceID id)
                        {
                            if (now.devices.find (id) == nullptr)
                                return true;

                            elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);
                            return holdSameDeviceStore (now, *savedState, id);
                        });
}

bool Project::markTracksChanged()
{
    // As markChanged() marks an element of the song: counted; and whether what changed is noted, to compare when asked.
    if (isWriting)
        return false;

    if (! song->isShowingOther())
        ++changeCount;

    if (changedSinceSave)
    {
        changedSinceAutosave = true;
        return false;
    }

    mayHaveChanged = true;
    return ! comparingTracksWhole;
}

void Project::tracksChanged (const std::vector<TrackChange>& tracks, const std::vector<TrackID>& reordered, const SongTracks&)
{
    // Past mostToCompare of them, the tracks and the master whole.
    if (! markTracksChanged())
        return;

    const auto addList = [this] (TrackID owner)
    {
        if (std::find (trackListsToCompare.begin(), trackListsToCompare.end(), owner) == trackListsToCompare.end())
            trackListsToCompare.push_back (owner);
    };

    // One added, taken out or come to another folder: its folders' lists too, before and after, so that one taken out and put
    // back at another place before the comparison compares by where it is among its list's others.
    for (const auto& track : tracks)
    {
        if (track.onMaster)
        {
            masterOwnToCompare = true;
            continue;
        }

        if (std::find (trackOwnToCompare.begin(), trackOwnToCompare.end(), track.id) == trackOwnToCompare.end())
            trackOwnToCompare.push_back (track.id);

        if (! track.wasThere || ! track.isThere || track.has (TrackChange::made) || track.has (TrackChange::place))
        {
            if (track.wasThere)
                addList (track.parentBefore);

            if (track.isThere)
                addList (track.parentAfter);
        }
    }

    for (const auto folder : reordered)
        addList (folder);

    if (trackOwnToCompare.size() + trackListsToCompare.size() > mostToCompare)
    {
        clearTracksToCompare();
        comparingTracksWhole = true;
    }
}

void Project::trackSwitchesChanged (const std::vector<TrackSwitchChange>& switches, const TrackSwitches&)
{
    // A mute toggled outside the history counts as its property did: an unsaved change, and as saved again toggled back.
    if (! markTracksChanged())
        return;

    for (const auto& change : switches)
    {
        if (change.onMaster)
            masterOwnToCompare = true;
        else if (std::find (trackOwnToCompare.begin(), trackOwnToCompare.end(), change.track) == trackOwnToCompare.end())
            trackOwnToCompare.push_back (change.track);
    }

    if (trackOwnToCompare.size() + trackListsToCompare.size() > mostToCompare)
    {
        clearTracksToCompare();
        comparingTracksWhole = true;
    }
}

void Project::clearTracksToCompare()
{
    trackOwnToCompare.clear();
    trackListsToCompare.clear();
    masterOwnToCompare = comparingTracksWhole = false;
}

bool Project::areTracksAsSaved() const
{
    if (! comparingTracksWhole && trackOwnToCompare.empty() && trackListsToCompare.empty() && ! masterOwnToCompare)
        return true;

    // Past mostToCompare, the tracks and the master whole (WholeState.h: holdSameChannels(), each with what it holds); else as
    // values, as that comparison compares them:
    // each list's tracks in their order, then each track's value and switches against the saved copy's of its ID (one look on
    // each side, counted, however many tracks the song has), one gone from both the same, and the master's.
    const auto now = getSongState (*song);

    if (comparingTracksWhole)
    {
        elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);
        return holdSameChannels (now, *savedState);
    }

    for (const auto owner : trackListsToCompare)
    {
        elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);
        countTrackElementWalked();
        countTrackElementWalked();

        if (! holdSameTrackList (now, *savedState, owner))
            return false;
    }

    for (const auto id : trackOwnToCompare)
    {
        countTrackElementWalked();
        countTrackElementWalked();

        if (! holdSameTrack (now, *savedState, id))
            return false;
    }

    return ! masterOwnToCompare || holdSameMaster (now, *savedState);
}

bool Project::areSendsAsSaved() const
{
    if (! comparingSendsWhole && sendsToCompare.empty() && sendTracksToCompare.empty())
        return true;

    // As values (WholeState.h), as the whole comparison compares them (holdSameSong(), each track's sends and what
    // is in them): past mostToCompare, the song's sends whole; else each track's sends' order, then each send against the
    // saved copy's of its ID, its track among it, one compared each (a send gone from both is the same).
    const auto now = getSongState (*song);
    elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);

    if (comparingSendsWhole)
        return holdSameSends (now, *savedState);

    return std::all_of (sendTracksToCompare.begin(), sendTracksToCompare.end(),
                        [this, &now] (TrackID track) { return holdSameTrackSendOrder (now, *savedState, track); })
           && std::all_of (sendsToCompare.begin(), sendsToCompare.end(),
                           [this, &now] (DeviceID id) { return holdSameSend (now, *savedState, id); });
}

bool Project::holdSameClip (ClipID clip, const SongState& now) const
{
    const auto* value = now.clips.find (clip);

    // Gone: its track compared whole (holdSameTrackClips()); or on a track compared whole anyway (one of those, or a track
    // that notified whole: added back), which finds it.
    if (value == nullptr || tracksToCompare.contains (value->track) || isTrackComparedWhole (value->track))
        return true;

    // Against the saved copy's clip of its ID (its track among its value), as a value, by its ID: one compared.
    elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);
    return phazite::holdSameClip (now, *savedState, clip);
}

bool Project::holdSameTrackClips (TrackID track, const SongState& now) const
{
    if (! hasTrack (*song, track) || isTrackComparedWhole (track))
        return true; // gone: what it was taken out of notified, and is compared whole; or compared whole anyway

    // Its clips, in their order, against the saved copy's clips of its ID.
    return phazite::holdSameTrackClips (now, *savedState, track);
}

bool Project::isWholeAsSaved() const
{
    jassert (isMainThread());
    elementsComparedWithSaved.fetch_add (1, std::memory_order_relaxed);
    return savedState.has_value() && holdSameSong (getSongState (*song), *savedState);
}

void Project::setWriteStartForTests (std::function<void()> called)
{
    jassert (isMainThread());
    autosaveWriter->setAtStart (std::move (called));
}

void Project::takeAsSavedForTests()
{
    jassert (isMainThread());
    rememberSavedState();
    changedSinceSave = changedSinceAutosave = false;
    changesOutsideHistory = getOwnChangesOutsideHistory();
}

//==============================================================================
AutosaveTimer::AutosaveTimer (Project& p, int interval, int firstDelay)
    : project (p),
      intervalSeconds (interval),
      firstDelaySeconds (firstDelay)
{
    startTimer (250);
}

void AutosaveTimer::setAutoSave (bool shouldAutoSave)
{
    autoSave = shouldAutoSave;
    changedSince = 0;
}

AutosaveTimer::~AutosaveTimer()
{
    stopTimer();
}

void AutosaveTimer::timerCallback()
{
    // While the versions' names are written into the project's file nothing else is, nor forgotten, a recording that begins or
    // ends meanwhile least of all: seen at the next tick.
    if (project.isWritingVersionsNames())
        return;

    const auto recording = isRecording (project.getSong());
    const auto recordingEnded = wasRecording && ! recording;
    recordingBegins = recording && (recordingBegins || ! wasRecording);
    wasRecording = recording;

    // A write that finished, of the project file (Auto Save) or of the autosave: one that failed counts its changes as not
    // written, so they are written again, and after a few in a row the app says so.
    if (const auto autosaving = project.isAutosaving(); wasAutosaving && ! autosaving)
    {
        const auto wasSave = project.hasBackgroundSave();

        if (wasSave ? project.finishBackgroundSave() : ! project.takeAutosaveFailure())
        {
            failures = 0;
        }
        else
        {
            juce::Logger::writeToLog ((wasSave ? "Auto save failed: " + project.getFile().getFullPathName()
                                               : "Autosave failed: " + Project::getAutosaveFile (project.getFile()).getFullPathName()));

            if (++failures == failuresToReport && onRepeatedFailures != nullptr)
                onRepeatedFailures();
        }
    }

    wasAutosaving = project.isAutosaving();

    // Never halfway through a drag, nor while something is tried in place (Swap), which may yet be put back.
    if ((recording && ! recordingBegins) || wasAutosaving || Gesture::isInProgress (project.getSong())
        || Trial::isInProgress (project.getSong()))
        return;

    // Auto Save: a moment after the last change, as VS Code's afterDelay; while the song plays, at most every few seconds.
    if (autoSave)
    {
        const auto now = devices::Clock::getMillisecondCounter();

        if (const auto changes = project.getChangeCount() + project.getSong().getChangesOutsideHistory(); changes != lastChangeCount)
        {
            lastChangeCount = changes;
            lastChangeAt = now;
        }

        if (! project.hasUnsavedChanges())
        {
            recordingBegins = false;
            return;
        }

        const auto quiet = now - lastChangeAt >= (juce::uint32) autoSaveDelayMs;
        const auto playingTooSoon = isSongPlaying (project.getSong()) && now - savedAt < (juce::uint32) playingSaveSeconds * 1000;

        if (recordingBegins || recordingEnded || (quiet && ! playingTooSoon))
            saveDue = true;

        if (saveDue && havePluginStates())
        {
            saveDue = recordingBegins = false;
            project.saveInBackground();
            wasAutosaving = project.isAutosaving();
            savedAt = now;
            tellOlderPluginStates();
        }

        return;
    }

    if (! project.hasChangesToAutosave())
    {
        changedSince = 0;
        recordingBegins = false;
        return;
    }

    const auto now = devices::Clock::getMillisecondCounter();

    if (changedSince == 0)
        changedSince = now;

    // Due once changes have waited; while the song plays, once it stops, unless it plays on for too long.
    const auto wait = (juce::uint32) (autosavedOnce ? intervalSeconds : firstDelaySeconds) * 1000;
    const auto waited = now - changedSince;
    const auto playing = isSongPlaying (project.getSong());

    if (recordingBegins || recordingEnded
        || (waited >= wait && (! playing || waited >= wait + (juce::uint32) maxWaitWhilePlayingSeconds * 1000)))
    {
        if (! havePluginStates())
            return;

        project.autosaveInBackground();
        wasAutosaving = project.isAutosaving();
        recordingBegins = false;
        autosavedOnce = true;
        changedSince = 0;
        tellOlderPluginStates();
    }
}

bool AutosaveTimer::havePluginStates()
{
    // Asked at once, those that may have changed, again at each tick until every answer is in or given up on: the write then
    // asks none (Project::saveInBackground()).
    return askPluginStates (project.getSong(), false);
}

void AutosaveTimer::tellOlderPluginStates()
{
    if (auto older = getPluginsWithOlderStates (project.getSong()); older != toldOlder)
    {
        toldOlder = std::move (older);

        if (! toldOlder.isEmpty() && onOlderPluginStates != nullptr)
            onOlderPluginStates (toldOlder);
    }
}
} // namespace phazite
