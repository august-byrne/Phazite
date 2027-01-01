// SPDX-License-Identifier: AGPL-3.0-or-later
// A DAWproject taken in (internal/DawProject.h): as a new project's song (importDawProjectAsNew()), and as a branch from the
// version it came from (importDawProjectAsBranch()), in steps on the history's thread and the message thread.
#include "internal/DawProject.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/SongPieces.h"
#include "model/versions/internal/VersionHistory.h"

#include <PhaziteText/model-project.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::model::project;

juce::StringArray importDawProjectAsNew (Song& song, const DawProjectFile& in, const UnpackedAudio& beside)
{
    // Moved by a rename, as the folder it was unpacked into is on the project's drive.
    const auto folder = song.getFile().getSiblingFile ("Audio");
    folder.createDirectory();
    UnpackedAudio moved;
    std::map<juce::File, juce::File> places; // where each file went: one sound at two paths was unpacked as one file

    for (const auto& [path, unpacked] : beside.files)
    {
        auto place = places.find (unpacked);

        if (place == places.end())
        {
            const auto target = folder.getNonexistentChildFile (unpacked.getFileNameWithoutExtension(), unpacked.getFileExtension(), false);

            if (! unpacked.moveFileTo (target))
                continue;

            place = places.emplace (unpacked, target).first;
            moved.made.push_back (target);
        }

        moved.files.emplace (path, place->second);
    }

    const auto notTaken = takeDawProject (song, in, moved);
    forgetUnusedAudio (moved, song);
    return notTaken;
}

bool importDawProjectAsBranch (ProjectContext& context, std::shared_ptr<const DawProjectFile> in,
                               const std::function<void (std::function<void (bool saved)>)>& saveProjectThen, ImportDone done)
{
    auto* history = getVersionHistory (context);
    auto* open = findSong (context);
    const auto* version = history != nullptr && in != nullptr ? history->findVersion (in->fromVersion) : nullptr;
    const auto refuse = [&done] (const juce::String& why)
    {
        if (done != nullptr)
            done (false, { why });

        return false;
    };

    if (open == nullptr || version == nullptr || in == nullptr || in->project == nullptr)
        return refuse (words::dawProject::notFromVersion);

    // Now left on its branch, never a version open in its place (docs/design/versions.md: A version open).
    if (! backToNow (context))
        return refuse (whyNotBackToNow (context));

    if (const auto whyNot = whyNotSwitchBranch (context); whyNot.isNotEmpty())
        return refuse (whyNot);

    if (! canSwitchBranch (context))
        return refuse (words::dawProject::notWhileBusy);

    // In steps, the window held from the first to the last (known bug 126): the version's song read on the history's thread;
    // made a song of its own here, with what came back taken in (its audio copied into the project); split and kept on the
    // history's thread; a branch from the version, with it, made here; and the switch to it, read there and made here, as any
    // switch is. What it adds takes IDs past the open song's, which no other branch has. A branch made is taken away again if
    // the switch doesn't finish, so that a cancelled import leaves nothing; done is told what came of it once it is over.
    struct Import
    {
        juce::StringArray said;
        juce::String branch;

        // Its audio, unpacked on the history's thread (known bug 126's review): what came of it, once it has, and whether to
        // stop, or to take it back as soon as it is done (an import cancelled or failed meanwhile).
        std::mutex lock;
        UnpackedAudio audio;
        bool unpacked = false, takeBack = false;
        std::atomic<bool> stop { false };
    };

    auto import = std::make_shared<Import>();
    const auto fromVersion = version->id;

    const auto takeInSong = [&context, in, import, fromVersion] (std::optional<SongState> state) -> VersionHistory::Taken
    {
        auto* reading = getVersionHistory (context);
        auto* songNow = findSong (context);
        const auto song = state.has_value() && songNow != nullptr
                              ? makeSong (std::move (*state), songNow->getFile(), songNow->getCacheFolder())
                              : nullptr;

        if (reading == nullptr || song == nullptr)
            return VersionHistory::Taken::refused (words::dawProject::versionUnreadable);

        countIDsFrom (*song, std::max (findNextID (*song), findNextID (*songNow)));
        import->said = takeDawProject (*song, *in, import->audio); // unpacked already: nothing more on this thread

        return VersionHistory::Taken::readAgain (
            [&context, import, fromVersion, taken = getSongState (*song), store = reading->getStore()]() -> VersionHistory::TakeIn
            {
                const auto pieces = splitSong (taken); // cut from its state, on the history's thread
                const auto kept = store->writeSong (pieces);
                store->getPieces().closeFiles();

                return [&context, import, fromVersion, kept, piece = pieces.song]() -> VersionHistory::Taken
                {
                    auto* making = getVersionHistory (context);

                    if (making == nullptr)
                        return false;

                    import->branch = kept ? making->makeBranchWithSong (fromVersion, piece) : juce::String();
                    auto plan = making->prepareSwitch (import->branch, true);

                    if (! plan.has_value())
                        return VersionHistory::Taken::refused (words::dawProject::noBranch);

                    return VersionHistory::Taken::readAgain (
                        [&context, plan = *plan, store = making->getStore()]() -> VersionHistory::TakeIn
                        {
                            auto read = std::make_shared<VersionHistory::SwitchRead> (VersionHistory::readSwitch (*store, plan));
                            return takeInSwitch (context, plan, read, 2);
                        });
                };
            });
    };

    // How far its unpacking is, for the progress window.
    const auto progress = std::make_shared<std::atomic<float>> (-1.0f);

    return startCommandRead (
        context, *history, words::dawProject::reading (getDisplayName (*version), in->file.getFileName()),
        [store = history->getStore(), piece = version->song, takeInSong, import, in, audioFolder = open->getFile().getSiblingFile ("Audio"),
         progress = progress]() -> VersionHistory::TakeIn
        {
            auto state = readCommitState (*store, piece);
            store->getPieces().closeFiles();
            auto audio = unpackDawProjectAudio (
                *in, audioFolder, [import] { return import->stop.load(); }, [progress] (float fraction) { *progress = fraction; });

            {
                const std::scoped_lock held (import->lock);
                import->audio = std::move (audio);
                import->unpacked = true;

                if (import->takeBack)
                    for (const auto& file : import->audio.made)
                        file.deleteFile();
            }

            return [takeInSong, state = std::move (state)] { return takeInSong (state); };
        },
        [&context, import, done, saveProjectThen] (bool did)
        {
            auto* historyNow = getVersionHistory (context);

            // The audio it unpacked that nothing plays taken away: all of it, where it didn't finish (as soon as it is done
            // unpacking, if it isn't yet).
            {
                import->stop = ! did;
                const std::scoped_lock held (import->lock);

                if (! import->unpacked)
                    import->takeBack = true;
                else if (auto* song = findSong (context); did && song != nullptr)
                    forgetUnusedAudio (import->audio, *song);
                else if (import->branch.isEmpty()) // else once the branch made, whose song names them, is gone (below)
                    for (const auto& file : import->audio.made)
                        file.deleteFile();
            }

            if (did)
                saveProjectThen (
                    [&context] (bool saved)
                    {
                        // As every switch: the branch's record names the song made for it until the project file holds it.
                        if (auto* now = getVersionHistory (context); now != nullptr && saved)
                            now->switchSaved();
                    });
            else if (historyNow != nullptr && import->branch.isNotEmpty())
                historyNow->whenNotCopying (
                    [&context, import]
                    {
                        auto* making = getVersionHistory (context);

                        if (making == nullptr)
                            return;

                        // Its audio only once nothing names it: the branch gone. One that can't go now (a commit being
                        // written) stays whole, with the audio it plays, which Clean Up can offer later; and is said.
                        if (making->deleteBranch (import->branch, true))
                        {
                            const std::scoped_lock held (import->lock);

                            for (const auto& file : import->audio.made)
                                file.deleteFile();
                        }
                        else
                        {
                            making->readingProblem = words::dawProject::branchStays;
                            making->tellNow();
                        }
                    });

            if (done != nullptr)
                done (did, did ? import->said : juce::StringArray (historyNow != nullptr ? historyNow->readingProblem : juce::String()));
        },
        progress);
}
} // namespace phazite
