// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ClipRenders.h"
#include "devices/core/Processor.h"
#include "internal/AudioClips.h"
#include "internal/Clips.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/TracksArea.h"
#include "model/engine/AudioFiles.h"
#include "model/playback/internal/PlaybackSession.h"

#include <algorithm>
#include <juce_events/juce_events.h>
#include <set>
#include <span>
#include <utility>

namespace phazite
{
namespace
{
    // How long the clips must stay as they are before renders start; and how often the sources of renders that failed are
    // looked at.
    constexpr int quietMilliseconds = 300, failedCheckMilliseconds = 2000;

    // What a render is made from.
    struct Recipe
    {
        juce::File source;
        stretch::Settings settings;
    };

    // Whether renders can be written into a folder: it is one, or can be made, and may be written in.
    bool canWriteInto (const juce::File& folder)
    {
        return folder.createDirectory().wasOk() && folder.isDirectory() && folder.hasWriteAccess();
    }

    // The renders the song's clips play, each with what it is made from: named for their sources as last asked about
    // (getRenderFile()), or as the disk says now if asked to ask.
    std::map<juce::File, Recipe> getNeededRenders (const Song& song, bool askSources = false)
    {
        std::map<juce::File, Recipe> needed;
        std::set<juce::String> asked;

        for (const auto clip : getAudioClips (song))
        {
            if (const auto settings = getClipStretch (song, clip); ! stretch::isUnchanged (settings))
            {
                const auto source = getClipFile (song, clip);

                if (askSources && asked.insert (source.getFullPathName()).second)
                    askFileIdentity (source);

                needed.emplace (getPlayedFile (song, clip), Recipe { source, settings });
            }
        }

        return needed;
    }

    // How many frames a render will have: its source's, stretched; one at least. On its job, which asks the disk.
    juce::int64 readRenderLength (const Recipe& recipe)
    {
        const auto reader = makeAudioReader (recipe.source);
        return std::max<juce::int64> (1, stretch::getStretchedLength (reader != nullptr ? reader->lengthInSamples : 0, recipe.settings));
    }

    // How many renders renderClipAudio() made, on the message thread and elsewhere (countClipRendersMade()).
    std::atomic<int> madeOnMessageThread { 0 }, madeElsewhere { 0 };

    // What the tests have called as the stretcher asks whether to stop (setClipRenderStopSeam()).
    std::function<void (const std::function<bool()>&)> clipRenderStopSeam;

    // What the tests have called as a render is about to take its place (setClipRenderPlaceSeam()).
    std::function<void (const juce::File&)> clipRenderPlaceSeam;

    // How many renders makeClipRenders() waited for (countClipRenderWaits()).
    std::atomic<int> rendersWaitedFor { 0 };

    // The ClipRenders alive, each keeping a song's renders: on the message thread, which makes and destroys them and finds
    // what they are making (findMissingClipRenders()).
    std::vector<const ClipRenders*>& getKeepers()
    {
        static std::vector<const ClipRenders*> keepers;
        return keepers;
    }

    // Waits while the song's background threads make a render they have begun, and neither ended nor were stopped, telling
    // how far it has come and asking whether to stop, about as often as the stretcher would. Whether it waited.
    bool waitForUnderWay (const std::weak_ptr<const ClipRenderUnderWay>& underWay, const std::function<bool()>& shouldStop,
                          const std::function<void (juce::int64)>& tell)
    {
        auto waited = false;

        for (;;)
        {
            const auto making = underWay.lock();

            if (making == nullptr || ! making->begun.load() || making->ended.load() || making->stopped.load())
                return waited;

            if (! std::exchange (waited, true))
                ++rendersWaitedFor;

            tell (making->written.load (std::memory_order_relaxed));

            if (shouldStop != nullptr && shouldStop())
                return waited;

            making->endedEvent.wait (20);
        }
    }
} // namespace

void setClipRenderStopSeam (std::function<void (const std::function<bool()>&)> seam)
{
    clipRenderStopSeam = std::move (seam);
}

void setClipRenderPlaceSeam (std::function<void (const juce::File&)> seam)
{
    clipRenderPlaceSeam = std::move (seam);
}

int countClipRenderWaits()
{
    return rendersWaitedFor.load();
}

void announceClipRenders (const Song& song, const juce::Array<juce::File>& made)
{
    if (made.isEmpty() || ! juce::MessageManager::existsAndIsCurrentThread())
        return;

    if (auto* session = findSession (song))
        session->update();
}

ClipRendersMade countClipRendersMade()
{
    return { madeOnMessageThread.load(), madeElsewhere.load() };
}

bool renderClipAudio (const juce::File& source, const stretch::Settings& settings, const juce::File& render,
                      const std::function<bool()>& shouldStop, std::atomic<juce::int64>* framesWritten)
{
    if (render.existsAsFile())
        return true;

    auto reader = makeAudioReader (source);

    if (reader == nullptr || reader->numChannels == 0 || reader->lengthInSamples <= 0)
        return false;

    // What isn't sound in a file of floats (NaN, an infinity) read as silence, sample by sample, as the engine reads it
    // (engine/audio/AudioFile.h): the stretcher would spread it over the whole render.
    const stretch::Source in { (int) reader->numChannels, reader->sampleRate, reader->lengthInSamples,
                               [&reader] (juce::AudioBuffer<float>& buffer, juce::int64 start, int frames)
                               {
                                   reader->read (&buffer, 0, frames, start, true, true);

                                   for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                                       for (auto& sample : std::span (buffer.getWritePointer (channel), (size_t) frames))
                                           sample = devices::soundOf (sample);
                               } };

    render.getParentDirectory().createDirectory();
    const auto part = render.getSiblingFile (render.getFileNameWithoutExtension() + "_"
                                             + juce::String::toHexString (juce::Random().nextInt64()) + ".part");
    auto rendered = false;

    if (auto file = std::make_unique<juce::FileOutputStream> (part); file->openedOk())
    {
        std::unique_ptr<juce::OutputStream> stream = std::move (file);
        const auto options = juce::AudioFormatWriterOptions {}
                                 .withSampleRate (in.sampleRate)
                                 .withNumChannels (in.numChannels)
                                 .withBitsPerSample (32)
                                 .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);

        if (auto writer = juce::WavAudioFormat().createWriterFor (stream, options))
            rendered = stretch::render (
                in, settings,
                [&writer, framesWritten] (const juce::AudioBuffer<float>& block, int frames)
                {
                    if (framesWritten != nullptr)
                        framesWritten->fetch_add (frames, std::memory_order_relaxed);

                    return writer->writeFromAudioSampleBuffer (block, 0, frames);
                },
                shouldStop);
    }

    // Someone else may have made it meanwhile: theirs is the same. One made since the look above is replaced in one step
    // (model/base/WholeFile.h: moveFileOver()), never deleted first, nor left absent a moment: a plan compiled then would
    // find no file, and play the clip silent (known bug 223). One that can't be replaced (open, on Windows) stays, and is
    // the same.
    if (rendered && ! render.existsAsFile())
    {
        if (clipRenderPlaceSeam != nullptr)
            clipRenderPlaceSeam (render);

        rendered = moveFileOver (part, render);

        if (rendered)
            ++(juce::MessageManager::existsAndIsCurrentThread() ? madeOnMessageThread : madeElsewhere);
    }

    part.deleteFile();
    return render.existsAsFile();
}

std::vector<ClipRenderToMake> findMissingClipRenders (const Song& song)
{
    std::vector<ClipRenderToMake> missing;

    for (const auto& [render, recipe] : getNeededRenders (song, true))
    {
        if (render.existsAsFile())
            continue;

        // The song's background threads' making of it, if they are making it.
        std::weak_ptr<const ClipRenderUnderWay> underWay;

        for (const auto* keeper : getKeepers())
            if (&keeper->getSong() == &song && underWay.expired())
                underWay = keeper->findUnderWay (render);

        missing.push_back ({ render, recipe.source, recipe.settings, getAudioFileInfo (recipe.source).lengthInSamples, underWay });
    }

    return missing;
}

juce::Array<juce::File> makeClipRenders (const std::vector<ClipRenderToMake>& renders, const std::function<bool()>& shouldStop,
                                         const std::function<void (double)>& progress)
{
    juce::Array<juce::File> made;
    std::vector<juce::int64> lengths;
    juce::int64 all = 0, before = 0;

    for (const auto& toMake : renders)
    {
        lengths.push_back (std::max<juce::int64> (1, stretch::getStretchedLength (toMake.sourceLength, toMake.settings)));
        all += lengths.back();
    }

    for (size_t i = 0; i < renders.size(); ++i)
    {
        if (shouldStop != nullptr && shouldStop())
            break;

        // How far it has come told as the stretcher asks whether to stop, between its blocks.
        std::atomic<juce::int64> written { 0 };
        const auto tell = [&] (juce::int64 frames)
        {
            if (progress != nullptr)
                progress (juce::jlimit (0.0, 1.0, (double) (before + std::min (frames, lengths[i])) / (double) all));
        };
        const auto asking = [&]
        {
            tell (written.load());

            if (clipRenderStopSeam != nullptr)
                clipRenderStopSeam (shouldStop);

            return shouldStop != nullptr && shouldStop();
        };

        // One the song's background threads are making is theirs, waited for (known bug 223); then it is there, and taken
        // as made, or, where they stopped or failed, made here.
        if (waitForUnderWay (renders[i].underWay, shouldStop, tell) && shouldStop != nullptr && shouldStop())
            break;

        if (renderClipAudio (renders[i].source, renders[i].settings, renders[i].render, asking, &written))
            made.add (renders[i].render);

        before += lengths[i];
    }

    return made;
}

bool renderMissingClipAudio (const Song& song, const std::function<bool()>& shouldStop)
{
    const auto missing = findMissingClipRenders (song);
    const auto made = makeClipRenders (missing, shouldStop);
    announceClipRenders (song, made);
    return made.size() == (int) missing.size() && ! (shouldStop != nullptr && shouldStop());
}

void purgeClipRenders (const Song& song)
{
    juce::Array<juce::File> played;

    for (const auto& [render, recipe] : getNeededRenders (song))
        played.add (render);

    for (const auto& entry : juce::RangedDirectoryIterator (song.getCacheFolder(), false, juce::String (renderFilePrefix) + "*"))
    {
        if (played.contains (entry.getFile()))
            continue;

        entry.getFile().deleteFile();
    }
}

//==============================================================================
ClipRenders::ClipRenders (const Song& s)
    : song (s),
      jobs ("Phazite clip renders", 2, juce::Thread::Priority::low),         // not user text: a thread's name
      looks ("Phazite clip renders' folder", 1, juce::Thread::Priority::low) // not user text: a thread's name
{
    getKeepers().push_back (this);
    song.getValues()->addListener (this);
    addFileIdentityListener (*this);
    update(); // which looks at the folder first
}

ClipRenders::~ClipRenders()
{
    auto& keepers = getKeepers();
    keepers.erase (std::remove (keepers.begin(), keepers.end(), this), keepers.end());
    song.getValues()->removeListener (this);
    removeFileIdentityListener (*this);
    stopTimer();
    jobs.removeAll (true); // each stops between blocks, and is waited for
    looks.removeAll (true);
    cancelPendingUpdate();
}

bool ClipRenders::isRendering() const
{
    for (const auto& [render, recipe] : getNeededRenders (song))
        if (! isThere (render) && ! hasFailed (render))
            return true;

    return false;
}

bool ClipRenders::isThere (const juce::File& render) const
{
    // Known there, and not found gone by an ask of the disk since (what plays asks about a render it plays as it plans).
    const auto known = present.find (render);

    if (known == present.end())
        return false;

    const auto gone = findWhenFoundGone (render);
    return ! (gone.has_value() && *gone > known->second);
}

bool ClipRenders::hasFailed (const juce::File& render) const
{
    return failed.find (render) != failed.end();
}

const std::vector<ClipID>& ClipRenders::getFailedClips() const
{
    // Each clip added or changed since the list was last settled, looked at alone, now that the song is whole again (nothing
    // of the song is read as the clips' listener is told: SongValues.h): listed if the render it plays failed, and no longer
    // if it plays another. The render named by its source's identity as known, without asking the disk (Playlist::tick()
    // asks this): a clip whose source's identity isn't known yet stays to be looked at, as the renders are found again
    // (update(), which may ask), which looks at every clip.
    std::set<ClipID> unknown;

    for (const auto clip : std::exchange (clipsToCheck, {}))
    {
        auto fails = false;

        if (isAudioClip (song, clip) && isRendered (song, clip))
        {
            const auto identity = findKnownFileIdentity (getClipFile (song, clip));

            if (identity.isEmpty())
            {
                unknown.insert (clip);
                continue;
            }

            fails = hasFailed (getRenderFileOf (song, identity, getClipStretch (song, clip)));
        }

        const auto listed = std::find (failedClips.begin(), failedClips.end(), clip);

        if (fails && listed == failedClips.end())
            failedClips.push_back (clip);
        else if (! fails && listed != failedClips.end())
            failedClips.erase (listed);
    }

    clipsToCheck = std::move (unknown);
    return failedClips;
}

ClipRenders::Progress ClipRenders::getProgress() const
{
    // Of all their frames, those of the renders made since none was being made and those of the renders being made: one
    // whose job hasn't read its length yet counts as long as those read so far in the batch are on average, with nothing of
    // it made. Its real length may lower the share a little as it comes in, which isn't shown: it shows what it showed last
    // until the share passes it (doneShown, reset as the batch ends: handleAsyncUpdate()).
    Progress progress;
    auto written = framesMade, all = framesMade;
    juce::int64 lengthsRead = rendersMade, lengthsToCome = 0;

    for (const auto& [render, made] : running)
    {
        if (made->stopped.load())
            continue;

        ++progress.renders;

        if (const auto length = made->length.load (std::memory_order_relaxed); length > 0)
        {
            written += std::min (made->written.load (std::memory_order_relaxed), length);
            all += length;
            ++lengthsRead;
        }
        else
        {
            ++lengthsToCome;
        }
    }

    if (progress.renders == 0 || lengthsRead == 0)
        return progress;

    const auto total = (double) all + (double) lengthsToCome * (double) all / (double) lengthsRead;
    progress.done = doneShown = std::max (juce::jlimit (0.0, 1.0, (double) written / total), doneShown);
    return progress;
}

std::weak_ptr<const ClipRenderUnderWay> ClipRenders::findUnderWay (const juce::File& render) const
{
    if (const auto made = running.find (render); made != running.end() && ! made->second->stopped.load())
        return made->second;

    return {};
}

std::optional<double> ClipRenders::getProgressOf (const juce::File& render) const
{
    const auto made = running.find (render);

    if (made == running.end() || made->second->stopped.load())
        return std::nullopt;

    const auto length = made->second->length.load (std::memory_order_relaxed);
    return length > 0 ? juce::jlimit (0.0, 1.0, (double) made->second->written.load (std::memory_order_relaxed) / (double) length) : 0.0;
}

void ClipRenders::update()
{
    const auto needed = getNeededRenders (song);

    // Those no clip plays any more stop, and leave the progress.
    for (const auto& [render, made] : running)
        if (needed.find (render) == needed.end())
            made->stopped.store (true);

    // Failures no clip needs are forgotten: a clip that needs one again (by Undo) tries it again.
    for (auto i = failed.begin(); i != failed.end();)
        i = needed.find (i->first) == needed.end() ? failed.erase (i) : std::next (i);

    // Another folder (a project saved somewhere else) is looked at before anything is made in it.
    if (song.getCacheFolder() != lookedAt)
        lookAtFolder();

    for (const auto& [render, recipe] : needed)
    {
        // Those known to be on the disk need nothing; nor do those being made. Nothing starts while the folder is being
        // looked at: what is there is known once that ends (handleAsyncUpdate(), which comes back here).
        if (isThere (render) || running.find (render) != running.end() || looking)
            continue;

        // One that failed waits for its source to change, which names another render, or, for one that failed as its folder
        // couldn't be written, for the folder to be one that can (which a check in the background finds:
        // checkFailedAgain(), and forgets it then).
        if (failed.contains (render))
            continue;

        ++rendersStarted;
        auto made = std::make_shared<Render>();
        running[render] = made;
        jobs.add (
            [this, toMake = recipe, file = render, shared = std::move (made)] (const BackgroundJobs::ShouldStop& shouldStop)
            {
                shared->begun.store (true);
                shared->length.store (readRenderLength (toMake), std::memory_order_relaxed);
                const std::function<bool()> stopping = [&] { return shouldStop() || shared->stopped.load(); };
                const auto asking = [&]
                {
                    if (clipRenderStopSeam != nullptr)
                        clipRenderStopSeam (stopping);

                    return stopping();
                };
                const auto rendered = renderClipAudio (toMake.source, toMake.settings, file, asking, &shared->written);
                const auto failedNow = ! rendered && ! stopping();

                // Whoever waits for it (makeClipRenders()) finds it there now, or makes it.
                shared->ended.store (true);
                shared->endedEvent.signal();
                jobFinished ({ file, rendered, failedNow, failedNow && ! canWriteInto (file.getParentDirectory()) });
            });
    }

    findFailedClips();
}

void ClipRenders::lookAtFolder()
{
    // One look at a time: one asked for meanwhile follows it, and looks at the folder as it is then.
    if (looking)
    {
        lookAgain = true;
        return;
    }

    looking = true;
    lookedAt = song.getCacheFolder();
    asksAtLook = countFileIdentityAsks();
    madeWhileLooking.clear();
    looks.add (
        [this, folder = lookedAt] (const BackgroundJobs::ShouldStop&)
        {
            std::vector<std::pair<juce::File, juce::String>> there; // each with its identity on the disk, read here

            for (const auto& file : folder.findChildFiles (juce::File::findFiles, false, juce::String (renderFilePrefix) + "*.wav"))
                there.emplace_back (file, readFileIdentity (file));

            {
                const juce::ScopedLock sl (finishedLock);
                lookFound = std::move (there);
                lookEnded = true;
            }

            triggerAsyncUpdate();
        });
}

void ClipRenders::findFailedClips()
{
    std::vector<ClipID> clips;

    if (! failed.empty())
        for (const auto clip : getAudioClips (song))
            if (isRendered (song, clip) && hasFailed (getPlayedFile (song, clip)))
                clips.push_back (clip);

    failedClips = std::move (clips);
    clipsToCheck.clear();
}

void ClipRenders::checkFailedAgain()
{
    stopTimer();

    // The folders of those that failed as they couldn't be written, looked at off the message thread (a drive that is slow
    // or gone mustn't hold the window), one check at a time: those that can be written now are tried again as it ends.
    if (! checkingFolders)
    {
        std::vector<juce::File> folders;

        for (const auto& [render, failure] : failed)
            if (failure.folderShut)
                if (const auto folder = render.getParentDirectory(); std::find (folders.begin(), folders.end(), folder) == folders.end())
                    folders.push_back (folder);

        if (! folders.empty())
        {
            checkingFolders = true;
            jobs.add (
                [this, folders] (const BackgroundJobs::ShouldStop&)
                {
                    std::vector<juce::File> open;

                    for (const auto& folder : folders)
                        if (canWriteInto (folder))
                            open.push_back (folder);

                    {
                        const juce::ScopedLock sl (finishedLock);
                        foldersChecked = std::move (open);
                        folderCheckEnded = true;
                    }

                    triggerAsyncUpdate();
                });
        }
    }

    update();

    // While some failed, their sources are looked at now and then: one that changed is tried again.
    if (! failed.empty())
        startTimer (failedCheckMilliseconds);
}

void ClipRenders::jobFinished (Finished job)
{
    {
        const juce::ScopedLock sl (finishedLock);
        finished.push_back (std::move (job));
    }

    triggerAsyncUpdate();
}

void ClipRenders::timerCallback()
{
    checkFailedAgain();
}

void ClipRenders::handleAsyncUpdate()
{
    std::vector<Finished> done;
    juce::Array<juce::File> made;
    std::vector<juce::File> open;
    std::vector<std::pair<juce::File, juce::String>> there;
    auto checked = false, looked = false;

    {
        const juce::ScopedLock sl (finishedLock);
        done.swap (finished);
        open.swap (foldersChecked);
        checked = std::exchange (folderCheckEnded, false);
        there.swap (lookFound);
        looked = std::exchange (lookEnded, false);
    }

    // What the folder holds, as it was looked at, and what the jobs made since the look began (which it may have missed). Each
    // found with its identity as the look read it, kept as the one known where none is (AudioFiles.h: keepFileIdentity()), so
    // that the first ask that finds it gone tells of it (fileIdentityChanged()), even one no plan had asked about before.
    if (looked)
    {
        looking = false;
        present.clear();

        for (const auto& [render, identity] : there)
        {
            present[render] = asksAtLook;
            keepFileIdentity (render, identity);
        }

        for (const auto& [render, known] : madeWhileLooking)
            present[render] = known;

        madeWhileLooking.clear();

        if (std::exchange (lookAgain, false))
            lookAtFolder();
    }

    // Those whose folders can be written now are forgotten, so that update() tries them again.
    if (checked)
    {
        checkingFolders = false;

        for (auto i = failed.begin(); i != failed.end();)
            i = i->second.folderShut && std::find (open.begin(), open.end(), i->first.getParentDirectory()) != open.end() ? failed.erase (i)
                                                                                                                          : std::next (i);
    }

    for (const auto& job : done)
    {
        if (const auto found = running.find (job.render); found != running.end())
        {
            if (! found->second->stopped.load())
            {
                framesMade += found->second->length.load (std::memory_order_relaxed);
                ++rendersMade;
            }

            running.erase (found);
        }

        // As its job found it on the disk as it ended.
        if (job.there)
        {
            made.add (job.render);
            present[job.render] = countFileIdentityAsks();

            if (looking)
                madeWhileLooking[job.render] = countFileIdentityAsks();
        }
        else if (job.failed)
        {
            failed[job.render] = { job.folderShut }; // not tried again until its source or its folder changes
        }
    }

    // None being made: the next progress starts over, with what update() starts next.
    if (running.empty())
    {
        framesMade = 0;
        rendersMade = 0;
        doneShown = 0.0;
    }

    announceClipRenders (song, made);
    update(); // starts what waited for one that stopped, or for the folder's look

    if (! failed.empty() && ! isTimerRunning())
        startTimer (failedCheckMilliseconds);
}

void ClipRenders::tracksChanged (const std::vector<TrackChange>& tracks, const std::vector<TrackID>&, const SongTracks&)
{
    if (std::any_of (tracks.begin(), tracks.end(), [] (const TrackChange& track) { return track.has (TrackChange::made); }))
        rendersMayChange();
}

void ClipRenders::tempoMapChanged()
{
    // The tempo the clips follow: a tempo changed, added or taken away, and the clips under it play at another speed now, from
    // a render of their own.
    rendersMayChange();
}

void ClipRenders::clipsChanged (const std::vector<SongValues::ClipChange>& clips, const std::vector<TrackID>&)
{
    // A clip's sound, or a clip added or taken out: the renders found again in a while. The clips listed as failed follow at
    // once by their IDs alone (nothing of the song is read as the clips' listener is told: SongValues.h): one taken out leaves
    // the list; one added, come back or changed (a paste, a duplicate, an undo, other settings) is looked at alone as the list
    // is next asked for (getFailedClips()), where any render failed; the list is found again whole as the renders are
    // (update()).
    for (const auto& change : clips)
    {
        if (! change.after.isValid())
        {
            std::erase (failedClips, change.id);
            clipsToCheck.erase (change.id);
        }
        else if (! failed.empty())
        {
            clipsToCheck.insert (change.id);
        }
    }

    rendersMayChange();
}

void ClipRenders::fileIdentityChanged (const juce::File&)
{
    // Whichever file it is: the renders the clips need are found again as they would be after a change of the clips. A
    // source written again names another render; a render found gone (what plays asks about the renders it plays) is made
    // again, as one an ask found gone since it was known there isn't taken for there (isThere()).
    rendersMayChange();
}

void ClipRenders::rendersMayChange()
{
    // The clips whose renders failed found again then too (update()), not at each change: a drag of a clip changes it at
    // every step, and the song isn't read as the clips' listener is told.
    startTimer (quietMilliseconds);
}
} // namespace phazite
